import 'fake-indexeddb/auto';
import {test} from 'node:test';
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {decodeAnyMessage} from '@sentinel/contracts';
import {NodeController} from '../src/controller';
import {EventJournal} from '../src/journal';
import {createNodeStore} from '../src/store';
import type {NodeCommand} from '../src/protocol';
const fixture=(path:string)=>decodeAnyMessage(readFileSync(new URL(`../../contracts/fixtures/v2/${path}.valid.json`,import.meta.url),'utf8'));
function setup(){
 const state=fixture('states/escudo');if(state.type!=='state'||state.version!==2)throw Error();
 state.payload.capabilities.capture=true;
 const store=createNodeStore();store.getState().select(state.device_id);store.getState().setLink('ble','connected');store.getState().receive(state,'ble',false,100);
 const meta={version:2 as const,device_id:state.device_id,boot_id:state.boot_id,revision:state.payload.revision,uptime_ms:2000,max_message_bytes:2048},sent:NodeCommand[]=[];
 const controller=new NodeController(store,new EventJournal('escudo-'+crypto.randomUUID()),()=>({ble:{channel:'ble',async connect(){return meta;},async readMetadata(){return meta;},startPolling(){},async send(m){sent.push(m);},async disconnect(){}},mqtt:{channel:'mqtt',async connect(){},async send(){assert.fail('Escudo must use BLE');},async disconnect(){}}}),()=>100);
 const stop=()=>{};
 return {state,store,controller,meta,sent,stop};
}
test('a node journal that restarts under the same device_id archives the old history instead of hiding new events',async()=>{
 const x=setup();x.store.getState().noteMetadata(x.meta,100);
 const resets:string[]=[];x.controller.observeHistoryReset(id=>resets.push(id));
 try{
 const base=fixture('events/escudo.deauth_burst');if(base.type!=='event')throw Error();
 const make=(id:string,boot:string,seq:number)=>({...base,message_id:id,boot_id:boot,payload:{...base.payload,journal_seq:seq}}) as typeof base;
 await x.controller.receive(make('old-1','old-boot',7),'ble');await x.controller.receive(make('old-2','old-boot',8),'ble');
 assert.equal(x.store.getState().events.length,2);assert.equal(resets.length,0,'replaying an older boot is not a reset');
 await x.controller.receive(make('new-9',x.meta.boot_id,9),'ble');assert.equal(resets.length,0,'a normal reboot keeps counting');
 await x.controller.receive(make('new-1',x.meta.boot_id,1),'ble');
 assert.equal(resets.length,1);
 const archives=await x.controller.journal.archives(base.device_id);
 assert.equal(archives.length,1);assert.equal(archives[0].events.length,3,'nothing was deleted, only moved to the archive');
 assert.deepEqual(x.store.getState().events.map(e=>e.message_id),['new-1'],'old messages are not shown as current');
 await x.controller.receive(make('new-2',x.meta.boot_id,2),'ble');
 assert.equal(resets.length,1);assert.equal((await x.controller.journal.archives(base.device_id)).length,1);
 assert.equal(x.store.getState().events.length,2);
 await new Promise(r=>setTimeout(r,20));
 assert.ok(x.sent.some(m=>JSON.stringify(m).includes('read_events')),'cursor recovery restarts from the empty journal');
 }finally{x.stop();}
});
test('simulator restart with the same ID (new boot, numbering back at 1) archives the old run; unrelated boots never collide',async()=>{
 const x=setup();x.store.getState().noteMetadata(x.meta,100);
 const resets:string[]=[];x.controller.observeHistoryReset(id=>resets.push(id));
 try{
 const base=fixture('events/escudo.deauth_burst');if(base.type!=='event')throw Error();
 const make=(boot:string,seq:number)=>({...base,message_id:`${boot}-e${seq}`,boot_id:boot,payload:{...base.payload,journal_seq:seq}}) as typeof base;
 // Previous simulator run: its own boot, events 1..3. It is the "current" boot while those events arrive.
 x.store.getState().noteMetadata({...x.meta,boot_id:'run-1'},100);
 for(const n of [1,2,3])await x.controller.receive(make('run-1',n),'mqtt');
 assert.equal(resets.length,0);assert.equal(x.store.getState().events.length,3);
 // Simulator stopped and restarted: new boot, in-memory journal counts from 1 again.
 x.store.getState().noteMetadata({...x.meta,boot_id:'run-2'},200);
 await x.controller.receive(make('run-2',1),'mqtt');
 assert.equal(resets.length,1);
 assert.deepEqual(x.store.getState().events.map(e=>e.message_id),['run-2-e1']);
 assert.equal((await x.controller.journal.archives(base.device_id))[0].events.length,3);
 await x.controller.receive(make('run-2',2),'mqtt');assert.equal(resets.length,1);assert.equal(x.store.getState().events.length,2);
 }finally{x.stop();}
});
test('returning to the app reconnects MQTT once, resumes from the confirmed cursor and never duplicates events',async()=>{
 const state=fixture('states/cebo');if(state.type!=='state')throw Error();
 const store=createNodeStore();store.getState().select(state.device_id);store.getState().receive(state,'mqtt',false,100);
 let connects=0,publishLive=true;const sent:NodeCommand[]=[];
 const meta={version:2 as const,device_id:state.device_id,boot_id:state.boot_id,revision:state.payload.revision,uptime_ms:2000,max_message_bytes:2048};
 const controller=new NodeController(store,new EventJournal('resume-'+crypto.randomUUID()),()=>({
  ble:{channel:'ble',async connect(){return meta;},async readMetadata(){return meta;},startPolling(){},async send(){},async disconnect(){}},
  mqtt:{channel:'mqtt',async connect(){
   connects++;store.getState().setLink('mqtt','connected');
   // Like the real node: after (re)connecting it keeps publishing live state; the first connection already has one.
   if(connects>1&&publishLive)setTimeout(()=>void controller.receive({...state,seq:state.seq+connects,uptime_ms:state.uptime_ms+5000*connects},'mqtt'),0);
  },async send(m){sent.push(m);},async disconnect(){}}}),()=>100);
 const settings={endpoint:'ws://192.0.2.1:9001/mqtt',deviceId:state.device_id},nap=()=>new Promise<void>(r=>setTimeout(r,0));
 await controller.resume(nap);assert.equal(connects,0,'never connected by the person: nothing to resume');
 await controller.connectMqtt(settings);assert.equal(connects,1);
 const base=fixture('events/cebo.http-repeated-auth');if(base.type!=='event')throw Error();
 const event={...base,device_id:state.device_id,boot_id:state.boot_id} as typeof base;
 await controller.receive(event,'mqtt');
 await controller.journal.confirmPage(state.device_id,{next_cursor:event.payload.journal_seq,retained_from:1,retained_to:event.payload.journal_seq,more:false,gap:false},0);await controller.loadHistory();
 const cursor=store.getState().cursor;assert.ok(cursor>0);
 await controller.resume(nap);assert.equal(connects,1,'still connected: no second connection');
 store.getState().setLink('mqtt','disconnected');sent.length=0;
 await Promise.all([controller.resume(nap),controller.resume(nap)]);
 assert.equal(connects,2,'one reconnection even if the app signals twice');
 const read=sent.filter(m=>m.payload.operation==='read_events');assert.equal(read.length,1);
 assert.equal((read[0].payload.args as {after_cursor:number}).after_cursor,cursor);
 await controller.receive(event,'mqtt');assert.equal(store.getState().events.length,1,'the same event is not stored twice');
 assert.equal(store.getState().cursor,cursor,'the cursor is not lowered');
 await controller.disconnectAll();store.getState().setLink('mqtt','disconnected');await controller.resume(nap);
 assert.equal(connects,2,'explicit disconnection is respected');
});
test('returning to the app without a live node state reconnects but neither recovers nor lowers the cursor',async()=>{
 const state=fixture('states/cebo');if(state.type!=='state')throw Error();
 const store=createNodeStore();store.getState().select(state.device_id);store.getState().receive(state,'mqtt',false,100);
 const sent:NodeCommand[]=[];let connects=0;
 const meta={version:2 as const,device_id:state.device_id,boot_id:state.boot_id,revision:state.payload.revision,uptime_ms:2000,max_message_bytes:2048};
 const controller=new NodeController(store,new EventJournal('resume-'+crypto.randomUUID()),()=>({
  ble:{channel:'ble',async connect(){return meta;},async readMetadata(){return meta;},startPolling(){},async send(){},async disconnect(){}},
  mqtt:{channel:'mqtt',async connect(){connects++;store.getState().setLink('mqtt','connected');},async send(m){sent.push(m);},async disconnect(){}}}),()=>100);
 await controller.connectMqtt({endpoint:'ws://192.0.2.1:9001/mqtt',deviceId:state.device_id});
 store.getState().setLink('mqtt','disconnected');
 await controller.resume(async()=>{},3);
 assert.equal(connects,2);assert.equal(sent.length,0,'no command is sent without a live state');
 assert.match(store.getState().error??'',/sin estado vivo/);
});
test('pressing Disconnect MQTT cancels the reconnection on return, and a new explicit connection re-enables it',async()=>{
 const state=fixture('states/cebo');if(state.type!=='state')throw Error();
 const store=createNodeStore();store.getState().select(state.device_id);store.getState().receive(state,'mqtt',false,100);
 let connects=0;
 const meta={version:2 as const,device_id:state.device_id,boot_id:state.boot_id,revision:state.payload.revision,uptime_ms:2000,max_message_bytes:2048};
 const controller=new NodeController(store,new EventJournal('resume-'+crypto.randomUUID()),()=>({
  ble:{channel:'ble',async connect(){return meta;},async readMetadata(){return meta;},startPolling(){},async send(){},async disconnect(){}},
  // Like the real transport: an explicit disconnect reports "disconnected" exactly like an OS-closed socket.
  mqtt:{channel:'mqtt',async connect(){connects++;store.getState().setLink('mqtt','connected');},async send(){},async disconnect(){store.getState().setLink('mqtt','disconnected');}}}),()=>100);
 const settings={endpoint:'ws://192.0.2.1:9001/mqtt',deviceId:state.device_id};
 await controller.connectMqtt(settings);assert.equal(connects,1);
 await controller.disconnectMqtt();assert.equal(store.getState().links.mqtt,'disconnected');
 await controller.resume(async()=>{},1);
 assert.equal(connects,1,'after Disconnect, coming back to the app must not reconnect');
 await controller.connectMqtt(settings);assert.equal(connects,2);
 store.getState().setLink('mqtt','disconnected'); // socket closed by the OS this time
 await controller.resume(async()=>{},1);assert.equal(connects,3,'an OS-closed socket after a deliberate connection is resumed');
});
