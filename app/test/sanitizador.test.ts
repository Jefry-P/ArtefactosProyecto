import 'fake-indexeddb/auto';
import {test} from 'node:test';
import assert from 'node:assert/strict';
import {NodeController} from '../src/controller';
import {EventJournal} from '../src/journal';
import {createNodeStore} from '../src/store';
import {SimulatedBle} from '../src/features/demo/simulatedBle';
import {createSanitizadorSession,formatBytes,blockedDomains,auditEvents} from '../src/features/sanitizador/model';

async function waitFor(check:()=>boolean,ms=4000){
 const end=Date.now()+ms;
 while(!check()){if(Date.now()>end)assert.fail('timeout waiting for condition');await new Promise(r=>setTimeout(r,5));}
}
function setup(){
 const store=createNodeStore();let ble!:SimulatedBle;
 const controller=new NodeController(store,new EventJournal('san-'+crypto.randomUUID()),sink=>{
  ble=new SimulatedBle(sink,{schedule:fn=>{fn();},tickMs:0,pollMs:0});
  return {ble,mqtt:{channel:'mqtt',async connect(){},async send(){assert.fail('Sanitizador must use BLE');},async disconnect(){}}};
 });
 const session=createSanitizadorSession(controller),stop=session.start();
 return {store,controller,session,stop,get ble(){return ble;}};
}
const profile=(x:ReturnType<typeof setup>)=>{const s=x.store.getState().snapshot;return s&&s.version===2?s.payload:null;};

test('formatBytes uses explicit binary units',()=>{
 assert.equal(formatBytes(0),'0 B');assert.equal(formatBytes(1536),'1.5 KiB');assert.equal(formatBytes(1048576),'1.0 MiB');assert.equal(formatBytes(-1),'No disponible');
});

test('end to end with the simulated node: mode, upstream, gateway, clients, rules and blocked domains',async()=>{
 const x=setup();
 try{
  await x.controller.connectBle();
  await waitFor(()=>profile(x)?.profile==='idle');
  await x.controller.send({operation:'set_mode',args:{mode:'sanitizador'}},'ble');
  await waitFor(()=>profile(x)?.profile==='sanitizador'&&profile(x)?.phase==='ready');
  const mode=x.store.getState().commands.find(c=>c.operation==='set_mode');
  assert.equal(mode?.status,'applied'); // confirmed by the node state, not by sending

  await x.controller.send({operation:'sanitizador.configure_upstream',args:{ssid:'LAB',wifi_password:'S3cret-pass-123'}},'ble');
  await waitFor(()=>{const p=profile(x);return p?.profile==='sanitizador'&&p.module.upstream==='connected';});
  await x.controller.send({operation:'sanitizador.gateway_start',args:{}},'ble');
  await waitFor(()=>{const p=profile(x);return p?.profile==='sanitizador'&&p.module.gateway_status==='running';});

  await x.controller.send({operation:'sanitizador.clients',args:{after:null,limit:4}},'ble');
  await waitFor(()=>x.session.view.getState().clientsLoaded);
  assert.equal(x.session.view.getState().clients.length,4);assert.equal(x.session.view.getState().clientsNext,'c4');
  await x.controller.send({operation:'sanitizador.clients',args:{after:'c4',limit:4}},'ble');
  await waitFor(()=>x.session.view.getState().clients.length===5);
  assert.equal(x.session.view.getState().clientsNext,null);

  await x.controller.send({operation:'sanitizador.rules.put',args:{rule_id:'rule-1',domain:'tracker.example',action:'block',include_subdomains:true}},'ble');
  await waitFor(()=>x.session.view.getState().rules.length===1);
  for(let i=0;i<14;i++)x.ble.tickOnce();
  await waitFor(()=>blockedDomains(x.store.getState().events).length>0);
  assert.ok(blockedDomains(x.store.getState().events).every(b=>b.domain==='tracker.example'&&b.origin==='simulated'));
  await waitFor(()=>x.store.getState().metrics.sanitizador!==undefined);

  // The password must not appear in the session command list or in stored events.
  const dump=JSON.stringify(x.store.getState().commands)+JSON.stringify(x.store.getState().events);
  assert.equal(dump.includes('S3cret-pass-123'),false);
 }finally{x.stop();await x.controller.disconnectAll();}
});

test('audit result arrives as an event marked simulated',async()=>{
 const x=setup();
 try{
  await x.controller.connectBle();await waitFor(()=>profile(x)?.profile==='idle');
  await x.controller.send({operation:'set_mode',args:{mode:'sanitizador'}},'ble');
  await waitFor(()=>profile(x)?.profile==='sanitizador'&&profile(x)?.phase==='ready');
  await x.controller.send({operation:'sanitizador.configure_upstream',args:{ssid:'LAB',wifi_password:'x'}},'ble');
  await waitFor(()=>{const p=profile(x);return p?.profile==='sanitizador'&&p.module.upstream==='connected';});
  await x.controller.send({operation:'sanitizador.audit',args:{dns_name:'example.com',https_url:'https://example.com/',portal_url:'http://example.com/check'}},'ble');
  await waitFor(()=>{const p=profile(x);return p?.profile==='sanitizador'&&p.module.audit_status==='running';});
  await new Promise(r=>setTimeout(r,1600)); // the simulated audit takes 1.5 s of node uptime
  x.ble.tickOnce();
  await waitFor(()=>auditEvents(x.store.getState().events).length>0);
  assert.equal(auditEvents(x.store.getState().events)[0].origin,'simulated');
 }finally{x.stop();await x.controller.disconnectAll();}
});
