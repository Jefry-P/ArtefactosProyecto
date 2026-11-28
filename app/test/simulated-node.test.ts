import {test} from 'node:test';
import assert from 'node:assert/strict';
import {checkModuleAckForCommand,makeModuleCommand,type V2CommandMessage,type V2CommandRequest,type V2Message} from '@sentinel/contracts';
import {SimulatedNode} from '../src/features/demo/simulatedNode';
import {validateMessage,type NodeMessage} from '../src/protocol';

function setup(provisioning={configured:false},bootId='boot-test',mqttAvailable?:()=>boolean){
 let t=0;const clock={advance(ms:number){t+=ms;}};
 const node=new SimulatedNode({now:()=>t,bootId,provisioning,mqttAvailable});
 let n=0;
 // Builds a command from the node's CURRENT metadata, like the controller does.
 async function run(request:V2CommandRequest,id=`cmd-${++n}`){
  const command=makeModuleCommand(node.metadata(),request,id,0);
  const messages=await node.handle(command as NodeMessage);
  // Every message must satisfy the shared contract, and every ACK must match its command.
  for(const m of messages){validateMessage(m as NodeMessage);if(m.type==='ack')assert.equal(checkModuleAckForCommand(command as V2CommandMessage,m),null);}
  return {command,messages,ack:messages[messages.length-1] as Extract<V2Message,{type:'ack'}>};
 }
 return {node,clock,run};
}
const toSanitizador=(x:ReturnType<typeof setup>)=>x.run({operation:'set_mode',args:{mode:'sanitizador'}});
const toCebo={operation:'set_mode',args:{mode:'cebo'}} as const;
const configureConnectivity={operation:'configure_connectivity',args:{
 ssid:'SIMULATED-NET',wifi_password:'fixture-only',mqtt_uri:'mqtt://offline.example:1883',
}} as const;
async function online(x:ReturnType<typeof setup>){
 await toSanitizador(x);
 await x.run({operation:'sanitizador.configure_upstream',args:{ssid:'LAB',wifi_password:'S3cret-pass'}});
 await x.run({operation:'sanitizador.gateway_start',args:{}});
}

test('set_mode goes accepted -> transitioning -> ready -> applied and bumps the revision once',async()=>{
 const x=setup(),before=x.node.metadata().revision;
 const {messages}=await toSanitizador(x);
 assert.deepEqual(messages.map(m=>m.type),['ack','state','state','ack']);
 const [accepted,transitioning,ready,applied]=messages as [any,any,any,any];
 assert.equal(accepted.payload.status,'accepted');
 assert.equal(transitioning.payload.phase,'transitioning');assert.equal(transitioning.payload.profile,'idle');
 assert.equal(ready.payload.phase,'ready');assert.equal(ready.payload.profile,'sanitizador');
 assert.equal(ready.payload.revision,before+1);assert.equal(applied.payload.status,'applied');
 assert.equal(ready.payload.capabilities.sanitizador,true);
});

test('Escudo is not simulated and is rejected, never faked; Cebo is supported',async()=>{
 const x=setup();
 const escudo=await x.run({operation:'set_mode',args:{mode:'escudo'}});
 assert.equal(escudo.ack.payload.status,'rejected');assert.equal(escudo.ack.payload.error,'not_implemented');
 assert.equal((await x.run(configureConnectivity)).ack.payload.status,'applied');
 assert.equal((await x.run(toCebo)).ack.payload.status,'applied');
});

test('Cebo requires saved connectivity and keeps the previous profile until provisioned',async()=>{
 const provisioning={configured:false},x=setup(provisioning);
 assert.equal(x.node.state().payload.connectivity_configured,false);
 await toSanitizador(x);
 const before=x.node.state().payload;
 assert.equal((await x.run(toCebo)).ack.payload.error,'invalid_state');
 assert.deepEqual(x.node.state().payload,before);
 assert.equal((await x.run(configureConnectivity)).ack.payload.error,'invalid_state');
 assert.equal(provisioning.configured,false);
 await x.run({operation:'set_mode',args:{mode:'idle'}});
 const saved=await x.run(configureConnectivity);
 assert.equal(saved.ack.payload.status,'applied');
 assert.ok(!JSON.stringify(saved.messages).includes('fixture-only'));
 assert.equal(x.node.state().payload.revision,saved.ack.payload.revision);
 assert.equal((await x.node.handle(saved.command)).at(-1)?.message_id,saved.ack.message_id);
 const changed=structuredClone(saved.command);
 if(changed.payload.operation!=='configure_connectivity')assert.fail();
 changed.payload.args.wifi_password='different-fixture';
 const conflict=(await x.node.handle(changed)).at(-1);
 assert.equal(conflict?.type==='ack'&&conflict.payload.error,'id_conflict');
 const reboot=setup(provisioning,'boot-after-restart');
 const restored=reboot.node.state().payload;
 assert.equal(restored.profile,'idle');
 assert.equal(restored.connectivity_configured,true);
 assert.equal(restored.transport.mqtt,'disconnected');
 assert.equal((await reboot.run(toCebo)).ack.payload.status,'applied');
 assert.equal((await reboot.run({operation:'cebo.start',args:{}})).ack.payload.status,'applied');
 assert.equal(reboot.node.state().payload.mqtt_discovery,'manual');
 assert.equal(reboot.node.state().payload.transport.mqtt,'connecting');
 reboot.clock.advance(2000);
 assert.equal(reboot.node.tick().find(m=>m.type==='state')?.payload.transport.mqtt,'connected');
});

test('automatic MQTT retries over BLE and keeps saved connectivity until a confirmed replacement',async()=>{
 let available=false;
 const provisioning={configured:false};
 const x=setup(provisioning,'discovery-boot',()=>available);
 const auto={operation:'configure_connectivity',args:{ssid:'SIMULATED-NET',wifi_password:'fixture-only'}} as const;
 const retry={operation:'cebo.retry_mqtt',args:{}} as const;
 assert.equal((await x.run(auto)).ack.payload.status,'applied');
 assert.equal(x.node.state().payload.mqtt_discovery,'idle');
 await x.run(toCebo);
 assert.equal(x.node.state().payload.mqtt_discovery,'searching');
 x.clock.advance(2000);
 assert.equal(x.node.tick().find(m=>m.type==='state')?.payload.mqtt_discovery,'failed');
 const refused=await x.node.handle(makeModuleCommand(x.node.metadata(),retry,'mqtt-retry'),'mqtt');
 assert.equal(refused[0]?.type==='ack'&&refused[0].payload.error,'unauthorized');
 available=true;
 assert.equal((await x.run(retry)).ack.payload.status,'applied');
 assert.equal(x.node.state().payload.mqtt_discovery,'searching');
 x.clock.advance(2000);
 const found=x.node.tick().find(m=>m.type==='state')!;
 assert.equal(found.payload.mqtt_discovery,'found');
 assert.equal(found.payload.transport.mqtt,'connected');

 assert.equal((await x.run(configureConnectivity)).ack.payload.error,'busy');
 assert.equal(x.node.state().payload.mqtt_discovery,'found');
 await x.run({operation:'set_mode',args:{mode:'idle'}});
 assert.equal(x.node.state().payload.mqtt_discovery,'idle');
 assert.equal(x.node.state().payload.connectivity_configured,true);
 const restored=setup(provisioning,'discovery-reboot');
 assert.equal(restored.node.state().payload.mqtt_discovery,'idle');
 assert.equal((await x.run(configureConnectivity)).ack.payload.status,'applied');
 assert.equal(x.node.state().payload.mqtt_discovery,'manual');
 await x.run(toCebo);
 x.clock.advance(2000);
 const manual=x.node.tick().find(m=>m.type==='state')!;
 assert.equal(manual.payload.mqtt_discovery,'manual');
 assert.equal(manual.payload.transport.mqtt,'connected');
});

test('Sanitizador operations are refused outside the Sanitizador profile',async()=>{
 const x=setup();
 const r=await x.run({operation:'sanitizador.clients',args:{after:null,limit:4}});
 assert.equal(r.ack.payload.status,'rejected');assert.equal(r.ack.payload.error,'invalid_state');
});

test('audit needs an upstream, runs as a job, and completes with an event and a queryable result',async()=>{
 const x=setup();await toSanitizador(x);
 const args={dns_name:'example.com',https_url:'https://example.com/',portal_url:'http://example.com/check'};
 assert.equal((await x.run({operation:'sanitizador.audit',args})).ack.payload.error,'upstream_unavailable');
 await x.run({operation:'sanitizador.configure_upstream',args:{ssid:'LAB',wifi_password:'S3cret-pass'}});
 const start=await x.run({operation:'sanitizador.audit',args},'audit-1');
 const result=(start.ack.payload as any).result;assert.deepEqual(result,{kind:'job',job_id:'audit-1'});
 assert.equal((await x.run({operation:'sanitizador.audit',args})).ack.payload.error,'busy');
 const pending=await x.run({operation:'sanitizador.audit_result',args:{job_id:'audit-1'}});
 assert.equal((pending.ack.payload as any).result.audit,null); // null is "not available yet", never success
 x.clock.advance(2000);
 const out=x.node.tick();
 const event=out.find(m=>m.type==='event') as any;
 assert.equal(event.payload.name,'sanitizador.audit');assert.equal(event.payload.origin,'simulated');
 out.forEach(m=>validateMessage(m as NodeMessage));
 const done=await x.run({operation:'sanitizador.audit_result',args:{job_id:'audit-1'}});
 assert.equal((done.ack.payload as any).result.audit.job_id,'audit-1');
});

test('upstream failure is reported by the node state, and the gateway cannot start without an upstream',async()=>{
 const x=setup();await toSanitizador(x);
 assert.equal((await x.run({operation:'sanitizador.gateway_start',args:{}})).ack.payload.error,'upstream_unavailable');
 const bad=await x.run({operation:'sanitizador.configure_upstream',args:{ssid:'DEMO-FALLO',wifi_password:'x'}});
 const state=bad.messages.find(m=>m.type==='state') as any;
 assert.equal(state.payload.module.upstream,'error');
});

test('clients are paged 4+1 with an opaque cursor, RSSI may be null with a reason',async()=>{
 const x=setup();await online(x);
 const first=(await x.run({operation:'sanitizador.clients',args:{after:null,limit:4}})).ack.payload as any;
 assert.equal(first.result.clients.length,4);assert.equal(first.result.more,true);assert.equal(first.result.next,'c4');
 const second=(await x.run({operation:'sanitizador.clients',args:{after:'c4',limit:4}})).ack.payload as any;
 assert.equal(second.result.clients.length,1);assert.equal(second.result.more,false);assert.equal(second.result.next,null);
 const all=[...first.result.clients,...second.result.clients];
 assert.ok(all.some((c:any)=>c.rssi===null&&c.rssi_reason!==null));
 assert.ok(all.every((c:any)=>c.rssi===null||c.rssi_reason===null));
 assert.equal((await x.run({operation:'sanitizador.clients',args:{after:'bad',limit:4}})).ack.payload.error,'revision_conflict');
});

test('a block rule produces blocked DNS events and counters; removing it stops them',async()=>{
 const x=setup();await online(x);
 const put=await x.run({operation:'sanitizador.rules.put',args:{rule_id:'rule-1',domain:'tracker.example',action:'block',include_subdomains:true}});
 assert.equal((put.ack.payload as any).result.kind,'sanitizador.rule');
 const seen:any[]=[];let metrics:any=null;
 for(let i=0;i<14;i++){x.clock.advance(1000);for(const m of x.node.tick()){validateMessage(m as NodeMessage);if(m.type==='event')seen.push(m);if(m.type==='metrics')metrics=m;}}
 const blocked=seen.filter(e=>e.payload.details.outcome==='blocked');
 assert.ok(blocked.length>0);assert.ok(blocked.every(e=>e.payload.details.domain==='tracker.example'&&e.payload.origin==='simulated'));
 assert.equal(metrics.payload.values.dns_blocked,blocked.length);
 assert.equal((await x.run({operation:'sanitizador.rules.remove',args:{rule_id:'rule-1'}})).ack.payload.status,'applied');
 assert.equal((await x.run({operation:'sanitizador.rules.remove',args:{rule_id:'rule-1'}})).ack.payload.error,'invalid_args');
});

test('traffic counters never decrease while the gateway runs',async()=>{
 const x=setup();await online(x);let last=-1;
 for(let i=0;i<10;i++){x.clock.advance(1000);for(const m of x.node.tick())if(m.type==='metrics'){const up=(m.payload as any).values.ipv4_upload_bytes;assert.ok(up>=last);last=up;}}
 assert.ok(last>0);
});

test('only blocked or failed DNS queries become events; normal ones are only counted',async()=>{
 const x=setup();await online(x);
 const kinds=new Set<string>();let queries=0,events=0;
 for(let i=0;i<30;i++){x.clock.advance(1000);for(const m of x.node.tick()){if(m.type==='event'){events++;kinds.add((m.payload as any).details.outcome);}if(m.type==='metrics')queries=(m.payload as any).values.dns_queries;}}
 assert.deepEqual([...kinds],['failed']); // no rule yet: only the periodic simulated timeouts
 assert.ok(queries>=28);assert.ok(events<queries/3);
});

test('events can be read back by cursor in pages of at most 8, without gaps',async()=>{
 const x=setup();await online(x);
 await x.run({operation:'sanitizador.rules.put',args:{rule_id:'rule-1',domain:'tracker.example',action:'block',include_subdomains:true}});
 for(let i=0;i<80;i++){x.clock.advance(1000);x.node.tick();}
 const page=await x.run({operation:'read_events',args:{after_cursor:0,limit:8}});
 const events=page.messages.filter(m=>m.type==='event');
 assert.equal(events.length,8);
 const result=(page.ack.payload as any).result;
 assert.equal(result.kind,'events');assert.equal(result.more,true);assert.equal(result.gap,false);
 assert.equal(result.next_cursor,8);assert.equal(result.retained_from,1);
});

test('stale, expired, duplicated and conflicting commands are handled like a real node',async()=>{
 const x=setup();
 // stale revision
 const stale=makeModuleCommand(x.node.metadata(),{operation:'get_state',args:{}},'stale-1',0);
 await toSanitizador(x);
 assert.equal(((await x.node.handle(stale as NodeMessage)).at(-1) as any).payload.error,'revision_conflict');
 // exact duplicate returns the same final ACK, no second execution
 const cmd=makeModuleCommand(x.node.metadata(),{operation:'sanitizador.rules.put',args:{rule_id:'r1',domain:'a.example',action:'block',include_subdomains:false}},'dup-1',0);
 const first=await x.node.handle(cmd as NodeMessage),again=await x.node.handle(cmd as NodeMessage);
 assert.equal(first.at(-1)!.message_id,again.at(-1)!.message_id);
 // same id, different content
 const other=makeModuleCommand(x.node.metadata(),{operation:'sanitizador.rules.put',args:{rule_id:'r2',domain:'b.example',action:'block',include_subdomains:false}},'dup-1',0);
 assert.equal(((await x.node.handle(other as NodeMessage)).at(-1) as any).payload.error,'id_conflict');
 // expired
 const old=makeModuleCommand(x.node.metadata(),{operation:'get_state',args:{}},'old-1',0);
 x.clock.advance(31000);
 assert.equal(((await x.node.handle(old as NodeMessage)).at(-1) as any).payload.error,'expired');
 // wrong boot
 const other_boot=makeModuleCommand({...x.node.metadata(),boot_id:'another-boot'},{operation:'get_state',args:{}},'boot-1',0);
 assert.equal(((await x.node.handle(other_boot as NodeMessage)).at(-1) as any).payload.error,'wrong_boot');
});

test('Wi-Fi secrets are never echoed in any message or kept in the journal',async()=>{
 const x=setup();await toSanitizador(x);
 const out=(await x.run({operation:'sanitizador.configure_upstream',args:{ssid:'LAB-SECRET-NET',wifi_password:'S3cret-pass-123'}})).messages;
 await x.run({operation:'sanitizador.configure_ap',args:{ssid:'Sentinel_Secure',wifi_password:'AP-secret-456',ipv4:'192.168.50.1',netmask:'255.255.255.0'}});
 const dump=JSON.stringify(out)+JSON.stringify((await x.run({operation:'read_events',args:{after_cursor:0,limit:8}})).messages);
 assert.equal(dump.includes('S3cret-pass-123'),false);assert.equal(dump.includes('AP-secret-456'),false);
});

test('any domain saved as a block rule joins the simulated queries and gets blocked',async()=>{
 const x=setup();await online(x);
 await x.run({operation:'sanitizador.rules.put',args:{rule_id:'rule-9',domain:'mi-sitio.example',action:'block',include_subdomains:false}});
 const domains=new Set<string>();
 for(let i=0;i<40;i++){x.clock.advance(1000);for(const m of x.node.tick())if(m.type==='event'&&(m.payload as any).details.outcome==='blocked')domains.add((m.payload as any).details.domain);}
 assert.deepEqual([...domains],['mi-sitio.example']);
});

test('Cebo: services start stopped, interactions are simulated events, stats mirror the metrics',async()=>{
 const x=setup({configured:true});
 await x.run(toCebo);
 assert.equal(x.node.tick().length,0); // stopped: nothing happens
 const start=await x.run({operation:'cebo.start',args:{}});
 assert.equal((start.messages[0] as any).payload.module.http.status,'running');
 const events:any[]=[];let metrics:any=null;
 for(let i=0;i<40;i++){x.clock.advance(1000);for(const m of x.node.tick()){validateMessage(m as NodeMessage);if(m.type==='event')events.push(m);if(m.type==='metrics')metrics=m;}}
 assert.ok(events.length>=8);
 assert.ok(events.every(e=>e.payload.name==='cebo.interaction'&&e.payload.origin==='simulated'));
 assert.deepEqual(new Set(events.map(e=>e.payload.severity)),new Set(['info','warning','critical']));
 assert.equal(metrics.payload.scope,'cebo');
 const stats=(await x.run({operation:'cebo.stats',args:{}})).ack.payload as any;
 assert.equal(stats.result.kind,'cebo.stats');
 assert.ok(stats.result.values.alerts>=metrics.payload.values.alerts);
});

test('Cebo configuration only changes the limits; services stay enabled and connections respect the maximum',async()=>{
 const x=setup({configured:true});await x.run(toCebo);await x.run({operation:'cebo.start',args:{}});
 const ok=await x.run({operation:'cebo.configure',args:{http_enabled:true,telnet_enabled:true,max_connections:2,idle_timeout_ms:2000}});
 const module=(ok.messages[0] as any).payload.module;
 assert.equal(module.max_connections,2);assert.equal(module.idle_timeout_ms,2000);
 assert.equal(module.http.status,'running');assert.equal(module.telnet.status,'running');
 for(let i=0;i<20;i++){
  x.clock.advance(1000);
  for(const m of x.node.tick()){
   validateMessage(m as NodeMessage);
   if(m.type==='metrics'){const v=(m.payload as any).values;assert.ok(v.http.active_connections+v.telnet.active_connections<=2);}
  }
 }
 const stop=await x.run({operation:'cebo.stop',args:{}});
 assert.equal((stop.messages[0] as any).payload.module.telnet.status,'stopped');
 x.clock.advance(1000);assert.equal(x.node.tick().filter(m=>m.type==='event').length,0);
});

test('MQTT channel: only a node in Cebo admits it, BLE-only operations are refused, and a mode change closes it',async()=>{
 let t=0;let n=0;
 const node=new SimulatedNode({now:()=>t,bootId:'boot-mqtt',profile:'cebo',provisioning:{configured:true},
  links:{ble:'advertising',wifi:'connected',mqtt:'connected'}});
 const over=async (request:V2CommandRequest,channel:'ble'|'mqtt')=>{
  const command=makeModuleCommand(node.metadata(),request,`m-${++n}`,0);
  const messages=await node.handle(command as NodeMessage,channel);
  for(const m of messages){validateMessage(m as NodeMessage);if(m.type==='ack')assert.equal(checkModuleAckForCommand(command as V2CommandMessage,m),null);}
  return messages[messages.length-1] as any;
 };
 const initial=node.state().payload as any;
 assert.equal(initial.profile,'cebo');assert.equal(initial.module.http.status,'running');assert.equal(initial.transport.mqtt,'connected');
 assert.equal((await over({operation:'cebo.stats',args:{}},'mqtt')).payload.status,'applied');
 assert.equal((await over({operation:'sanitizador.clients',args:{after:null,limit:4}},'mqtt')).payload.error,'unauthorized');
 assert.equal((await over({operation:'set_time',args:{timestamp:'2026-11-26T10:00:00.000Z'}},'mqtt')).payload.error,'unauthorized');
 assert.equal((await over({operation:'set_mode',args:{mode:'idle'}},'mqtt')).payload.status,'applied');
 assert.equal(node.currentProfile(),'idle');
 assert.equal((await over({operation:'get_state',args:{}},'mqtt')).payload.error,'invalid_state'); // no longer in Cebo
 assert.equal((await over({operation:'get_state',args:{}},'ble')).payload.status,'applied'); // BLE still works
});
