import 'fake-indexeddb/auto';
import {test} from 'node:test';
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {decodeAnyMessage} from '@sentinel/contracts';
import {NodeController} from '../src/controller';
import {EventJournal} from '../src/journal';
import {createNodeStore} from '../src/store';
import {createAlertStore,attachAlerts} from '../src/features/notifications/alerts';
import {createSystemAlerts,notificationId,type PermissionState,type SystemNotifier} from '../src/features/notifications/system';
import type {AppAlert} from '../src/features/notifications/policy';
import type {NodeCommand,NodeEvent} from '../src/protocol';
const fixture=(path:string)=>decodeAnyMessage(readFileSync(new URL(`../../contracts/fixtures/v2/${path}.valid.json`,import.meta.url),'utf8'));
function fake(initial:PermissionState,opts:{supported?:boolean;requestResult?:PermissionState;showFails?:boolean;requestFails?:boolean}={}){
 const calls={check:0,request:0,shown:[] as {alert:AppAlert;id:number}[]};let permission=initial;
 const notifier:SystemNotifier={
  supported:()=>opts.supported??true,
  async check(){calls.check++;return permission;},
  async request(){calls.request++;if(opts.requestFails)throw new Error('boom');permission=opts.requestResult??'granted';return permission;},
  async show(alert,id){if(opts.showFails)throw new Error('boom');calls.shown.push({alert,id});},
 };
 return {calls,notifier};
}
const alert=(key:string,simulated=true):AppAlert=>({key,device_id:'d',event_id:key,severity:'warning',title:simulated?'Actividad sospechosa en Cebo (simulada)':'Actividad sospechosa en Cebo',body:'HTTP · 192.0.2.2:45000 · auth_attempt',simulated,read:false});

test('permission is never requested automatically; only the explicit action asks',async()=>{
 const f=fake('prompt'),system=createSystemAlerts(f.notifier);
 await system.refresh();await system.deliver(alert('a'));
 assert.equal(f.calls.request,0);assert.equal(system.store.getState().permission,'prompt');assert.equal(f.calls.shown.length,0,'nothing is shown without permission');
 await system.enable();assert.equal(f.calls.request,1);assert.equal(system.store.getState().permission,'granted');
});
test('denying the permission keeps the app working and shows nothing',async()=>{
 const f=fake('prompt',{requestResult:'denied'}),system=createSystemAlerts(f.notifier);
 await system.enable();assert.equal(system.store.getState().permission,'denied');
 await system.deliver(alert('a'));assert.equal(f.calls.shown.length,0);assert.equal(system.store.getState().error,null);
});
test('failures are contained: no exception escapes and the state says what happened',async()=>{
 const noRequest=createSystemAlerts(fake('prompt',{requestFails:true}).notifier);
 await noRequest.enable();assert.match(noRequest.store.getState().error??'',/siguen visibles en la app/);
 const noShow=createSystemAlerts(fake('granted',{showFails:true}).notifier);await noShow.refresh();
 await noShow.deliver(alert('a'));assert.match(noShow.store.getState().error??'',/sigue en la app/);
});
test('where the platform has no system notifications, everything is a no-op',async()=>{
 const f=fake('granted',{supported:false}),system=createSystemAlerts(f.notifier);
 await system.refresh();await system.enable();await system.deliver(alert('a'));
 assert.equal(system.store.getState().permission,'unsupported');assert.equal(f.calls.check+f.calls.request+f.calls.shown.length,0);
});
test('notification ids are stable, positive 31-bit integers per alert',()=>{
 const id=notificationId('node:event-1');assert.equal(id,notificationId('node:event-1'));
 assert.ok(Number.isInteger(id)&&id>0&&id<=0x7fffffff);assert.notEqual(id,notificationId('node:event-2'));
});
test('simulated alerts reach the system notification with their label',async()=>{
 const f=fake('granted'),system=createSystemAlerts(f.notifier);await system.refresh();
 await system.deliver(alert('sim',true));await system.deliver(alert('real',false));
 assert.match(f.calls.shown[0].alert.title,/\(simulada\)/);assert.doesNotMatch(f.calls.shown[1].alert.title,/simulada/);
});
test('end to end: new live events notify once; repeats and recovered events never do',async()=>{
 const state=fixture('states/cebo');if(state.type!=='state')throw Error();
 const store=createNodeStore();store.getState().select(state.device_id);store.getState().setLink('mqtt','connected');store.getState().receive(state,'mqtt',false,100);
 const meta={version:2 as const,device_id:state.device_id,boot_id:state.boot_id,revision:state.payload.revision,uptime_ms:2000,max_message_bytes:2048},sent:NodeCommand[]=[];
 const controller=new NodeController(store,new EventJournal('sysalerts-'+crypto.randomUUID()),()=>({
  ble:{channel:'ble',async connect(){return meta;},async readMetadata(){return meta;},startPolling(){},async send(){},async disconnect(){}},
  mqtt:{channel:'mqtt',async connect(){},async send(m){sent.push(m);},async disconnect(){}}}),()=>100);
 const f=fake('granted'),system=createSystemAlerts(f.notifier);await system.refresh();
 const alerts=createAlertStore();
 attachAlerts(l=>controller.observeLiveEvents(l),alerts,a=>void system.deliver(a));
 const base=fixture('events/cebo.http-repeated-auth');if(base.type!=='event')throw Error();
 const make=(id:string,seq:number)=>({...base,device_id:state.device_id,boot_id:state.boot_id,message_id:id,payload:{...base.payload,journal_seq:seq}}) as NodeEvent;
 // The contract ties severity to suspicion, so an "info" event must come from the real benign fixture.
 const benignBase=fixture('events/cebo.http-benign');if(benignBase.type!=='event')throw Error();
 const benign=(id:string,seq:number)=>({...benignBase,device_id:state.device_id,boot_id:state.boot_id,message_id:id,payload:{...benignBase.payload,journal_seq:seq}}) as NodeEvent;
 const settle=()=>new Promise<void>(r=>setTimeout(r,0));
 await controller.receive(make('a',1),'mqtt');await settle();assert.equal(f.calls.shown.length,1);assert.match(f.calls.shown[0].alert.title,/\(simulada\)/);
 await controller.receive(make('a',1),'mqtt');await settle();assert.equal(f.calls.shown.length,1,'the same event again');
 await controller.receive(benign('i',2),'mqtt');await settle();assert.equal(f.calls.shown.length,1,'info never alerts');
 await controller.send({operation:'read_events',args:{after_cursor:0,limit:8}},'mqtt');
 await controller.receive(make('old',3),'mqtt');await settle();assert.equal(f.calls.shown.length,1,'events replayed by a recovery never notify');
 assert.equal(alerts.getState().alerts.length,1);
});
