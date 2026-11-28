import {createStore} from 'zustand/vanilla';
import type {NodeMessage} from '../../protocol';
import {alertFor,MAX_ALERTS,type AppAlert} from './policy';
export type AlertState={alerts:AppAlert[];unread:number;push:(alert:AppAlert)=>boolean;markAllRead:()=>void;dismiss:(key:string)=>void};
const unreadOf=(alerts:AppAlert[])=>alerts.filter(a=>!a.read).length;
/** In-memory only: the confirmed event history stays the source of truth; alerts are a convenience while the app is open. */
export function createAlertStore(){
 return createStore<AlertState>((set,get)=>({
  alerts:[],unread:0,
  push:alert=>{
   if(get().alerts.some(a=>a.key===alert.key))return false;
   set(s=>{const alerts=[alert,...s.alerts].slice(0,MAX_ALERTS);return {alerts,unread:unreadOf(alerts)};});return true;
  },
  markAllRead:()=>set(s=>({alerts:s.alerts.map(a=>({...a,read:true})),unread:0})),
  dismiss:key=>set(s=>{const alerts=s.alerts.filter(a=>a.key!==key);return {alerts,unread:unreadOf(alerts)};}),
 }));
}
export const alertStore=createAlertStore();
/** `observe` must deliver only LIVE, previously unseen events (see NodeController.observeLiveEvents). */
export function attachAlerts(observe:(listener:(message:NodeMessage)=>void)=>()=>void,store=alertStore,onNew?:(alert:AppAlert)=>void){
 return observe(message=>{
  if(message.type!=='event')return;
  const alert=alertFor(message);if(alert&&store.getState().push(alert))onNew?.(alert);
 });
}
