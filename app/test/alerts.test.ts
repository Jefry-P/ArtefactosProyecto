import 'fake-indexeddb/auto';
import {test} from 'node:test';
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {decodeAnyMessage} from '@sentinel/contracts';
import {NodeController} from '../src/controller';
import {EventJournal} from '../src/journal';
import {createNodeStore} from '../src/store';
import {alertFor,MAX_ALERTS} from '../src/features/notifications/policy';
import {createAlertStore,attachAlerts} from '../src/features/notifications/alerts';
import type {NodeCommand,NodeEvent,NodeMessage} from '../src/protocol';
const fixture=(path:string)=>decodeAnyMessage(readFileSync(new URL(`../../contracts/fixtures/v2/${path}.valid.json`,import.meta.url),'utf8'));
const event=(path:string):NodeEvent=>{const m=fixture(path);if(m.type!=='event')throw Error();return m;};
const withSeverity=(e:NodeEvent,severity:'info'|'warning'|'critical',origin:'simulated'|'real'='simulated')=>({...e,payload:{...e.payload,severity,origin}}) as NodeEvent;

test('only Cebo interactions rated warning or critical alert; an individual connection (info) does not',()=>{
 assert.equal(alertFor(withSeverity(event('events/cebo.http-repeated-auth'),'info')),null);
 assert.ok(alertFor(withSeverity(event('events/cebo.http-repeated-auth'),'warning')));
 assert.ok(alertFor(withSeverity(event('events/cebo.telnet-repeated-auth'),'critical')));
 assert.equal(alertFor(event('events/escudo.deauth_burst')),null,'other modules are out of scope for now');
 assert.equal(alertFor(event('events/cebo.http-benign')),null);
});
test('wording is neutral, simulated events are labelled, real ones are not',()=>{
 const sim=alertFor(withSeverity(event('events/cebo.http-repeated-auth'),'warning','simulated'));
 const real=alertFor(withSeverity(event('events/cebo.http-repeated-auth'),'warning','real'));
 assert.ok(sim&&real);assert.equal(sim.simulated,true);assert.match(sim.title,/\(simulada\)/);
 assert.equal(real.simulated,false);assert.doesNotMatch(real.title,/simulada/);
 const crit=alertFor(withSeverity(event('events/cebo.http-repeated-auth'),'critical'));assert.ok(crit);assert.equal(crit.severity,'critical');
 for(const a of [sim,real,crit])assert.doesNotMatch(`${a.title} ${a.body}`,/ataque|vulnerab|compromet|hack/i);
 assert.match(real.body,/6 intentos en 60 s/);
});
test('the alert points at the original event and never invents an id',()=>{
 const e=event('events/cebo.http-repeated-auth'),a=alertFor(withSeverity(e,'warning'));
 assert.ok(a);assert.equal(a.event_id,e.message_id);assert.equal(a.key,`${e.device_id}:${e.message_id}`);
});
test('the alert list deduplicates, caps at the limit, keeps newest first, and marks read/dismiss',()=>{
 const store=createAlertStore(),base=withSeverity(event('events/cebo.http-repeated-auth'),'warning');
 let observer:(m:NodeMessage)=>void=()=>{};attachAlerts(l=>{observer=l;return()=>{};},store);
 observer(base);observer(base);assert.equal(store.getState().alerts.length,1);assert.equal(store.getState().unread,1);
 for(let i=0;i<MAX_ALERTS+5;i++)observer({...base,message_id:`e-${i}`} as NodeEvent);
 assert.equal(store.getState().alerts.length,MAX_ALERTS);assert.equal(store.getState().alerts[0].event_id,`e-${MAX_ALERTS+4}`);
 store.getState().markAllRead();assert.equal(store.getState().unread,0);
 store.getState().dismiss(store.getState().alerts[0].key);assert.equal(store.getState().alerts.length,MAX_ALERTS-1);
 observer({...base,type:'state'} as unknown as NodeMessage);assert.equal(store.getState().alerts.length,MAX_ALERTS-1,'only events are considered');
});
test('live delivery: new events alert once; repeats and events replayed by a recovery do not',async()=>{
 const state=fixture('states/cebo');if(state.type!=='state')throw Error();
 const store=createNodeStore();store.getState().select(state.device_id);store.getState().setLink('mqtt','connected');store.getState().receive(state,'mqtt',false,100);
 const meta={version:2 as const,device_id:state.device_id,boot_id:state.boot_id,revision:state.payload.revision,uptime_ms:2000,max_message_bytes:2048},sent:NodeCommand[]=[];
 const controller=new NodeController(store,new EventJournal('alerts-'+crypto.randomUUID()),()=>({
  ble:{channel:'ble',async connect(){return meta;},async readMetadata(){return meta;},startPolling(){},async send(){},async disconnect(){}},
  mqtt:{channel:'mqtt',async connect(){},async send(m){sent.push(m);},async disconnect(){}}}),()=>100);
 const live:string[]=[],all:string[]=[];
 controller.observeLiveEvents(m=>{if(m.type==='event')live.push(m.message_id);});
 controller.observeMessages(m=>{if(m.type==='event')all.push(m.message_id);});
 const make=(id:string,seq:number)=>({...withSeverity(event('events/cebo.http-repeated-auth'),'warning'),device_id:state.device_id,boot_id:state.boot_id,message_id:id,payload:{...event('events/cebo.http-repeated-auth').payload,severity:'warning',journal_seq:seq}}) as NodeEvent;
 await controller.receive(make('a',1),'mqtt');assert.deepEqual(live,['a']);
 await controller.receive(make('a',1),'mqtt');assert.deepEqual(live,['a'],'the same event again is not a new alert');
 await controller.send({operation:'read_events',args:{after_cursor:0,limit:8}},'mqtt');
 assert.ok(sent.some(m=>m.payload.operation==='read_events'));
 await controller.receive(make('b',2),'mqtt');
 assert.deepEqual(live,['a'],'an event delivered while a recovery page is pending is history, not a live alert');
 assert.ok(all.includes('b'),'it is still stored and visible in the history');
 assert.equal(store.getState().events.some(e=>e.message_id==='b'),true);
});
