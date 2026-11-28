import {test} from 'node:test';
import assert from 'node:assert/strict';
import {createNotifier,CHANNEL,type LocalNotificationsApi} from '../src/features/notifications/notifierFactory';
import type {AppAlert} from '../src/features/notifications/policy';
const alert:AppAlert={key:'d:e1',device_id:'d',event_id:'e1',severity:'warning',title:'Actividad sospechosa en Cebo (simulada)',body:'HTTP · 192.0.2.2:45000 · auth_attempt',simulated:true,read:false};
/** Behaves like a Capacitor plugin proxy: looking up `then` is a bug that the real runtime turns into a hung promise. */
function pluginLike(display='prompt'){
 const calls:{name:string;arg?:unknown}[]=[],thenLookups:string[]=[];
 const target:LocalNotificationsApi={
  async checkPermissions(){calls.push({name:'check'});return {display};},
  async requestPermissions(){calls.push({name:'request'});return {display:'granted'};},
  async createChannel(arg){calls.push({name:'channel',arg});},
  async schedule(arg){calls.push({name:'schedule',arg});return {};},
  async addListener(){calls.push({name:'listen'});return {async remove(){calls.push({name:'removed'});}};},
 };
 const api=new Proxy(target,{get(t,prop,r){
  if(prop==='then'){thenLookups.push('then');return(_res:unknown,rej:(e:Error)=>void)=>rej(new Error('plugin proxy was resolved as a promise'));}
  return Reflect.get(t,prop,r);
 }});
 return {api,calls,thenLookups};
}
test('the plugin proxy is never awaited or resolved as a promise (the bug that left the button doing nothing)',async()=>{
 const p=pluginLike('prompt'),notifier=createNotifier(()=>'android',p.api);
 assert.equal(notifier.supported(),true);
 assert.equal(await notifier.check(),'prompt');
 assert.equal(await notifier.request(),'granted');
 await notifier.show(alert,42);
 const stop=notifier.onTap?.(()=>{});stop?.();await new Promise(r=>setTimeout(r,0));
 assert.deepEqual(p.thenLookups,[]);
});
test('permission states map to prompt, granted and denied',async()=>{
 for(const [display,expected] of [['granted','granted'],['denied','denied'],['prompt','prompt'],['prompt-with-rationale','prompt']] as const){
  assert.equal(await createNotifier(()=>'android',pluginLike(display).api).check(),expected);
 }
});
test('a notification goes through its channel with the original event reference and the simulated label',async()=>{
 const p=pluginLike(),notifier=createNotifier(()=>'android',p.api);await notifier.show(alert,42);
 const scheduled=p.calls.find(c=>c.name==='schedule')?.arg as {notifications:{id:number;title:string;channelId:string;extra:Record<string,string>;isExactNotification:boolean}[]};
 assert.equal(scheduled.notifications[0].id,42);assert.equal(scheduled.notifications[0].channelId,CHANNEL);
 assert.match(scheduled.notifications[0].title,/\(simulada\)/);assert.deepEqual(scheduled.notifications[0].extra,{device_id:'d',event_id:'e1'});
 assert.equal(scheduled.notifications[0].isExactNotification,false,'an immediate alert must not ask for exact-alarm access');
 assert.deepEqual(p.calls.map(c=>c.name),['channel','schedule'],'the channel exists before the notification is scheduled');
});
test('outside Android nothing is supported, and a failing listener never breaks the app',()=>{
 assert.equal(createNotifier(()=>'web',pluginLike().api).supported(),false);
 const broken=pluginLike().api;broken.addListener=()=>{throw new Error('native');};
 assert.doesNotThrow(()=>createNotifier(()=>'android',broken).onTap?.(()=>{}));
});
