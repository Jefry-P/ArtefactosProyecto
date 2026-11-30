import {createStore} from 'zustand/vanilla';
import type {AppAlert} from './policy';
export type PermissionState='unknown'|'prompt'|'granted'|'denied'|'unsupported';
/** Port to the operating system, so the logic is testable without Android. */
export interface SystemNotifier{
 supported():boolean;
 check():Promise<PermissionState>;
 request():Promise<PermissionState>;
 show(alert:AppAlert,id:number):Promise<void>;
 onTap?(listener:()=>void):()=>void;
}
export type SystemAlertState={permission:PermissionState;error:string|null};
/** Stable positive 31-bit id per alert: the same alert replaces its own notification instead of stacking. */
export function notificationId(key:string):number{
 let hash=0;for(const char of key)hash=(Math.imul(hash,31)+char.charCodeAt(0))|0;
 return (hash&0x7fffffff)||1;
}
/**
 * System notifications for alerts that are ALREADY accepted as new and live by the in-app alert list.
 * Never asks for permission by itself, and every failure is contained: the in-app alerts keep working.
 * Local notifications only exist while the app process is alive; they are not push.
 */
export function createSystemAlerts(notifier:SystemNotifier){
 const store=createStore<SystemAlertState>(()=>({permission:notifier.supported()?'unknown':'unsupported',error:null}));
 const refresh=async()=>{
  if(!notifier.supported())return;
  try{store.setState({permission:await notifier.check()});}catch{store.setState({error:'No se pudo consultar el permiso de notificaciones.'});}
 };
 const enable=async()=>{
  if(!notifier.supported())return;
  try{store.setState({permission:await notifier.request(),error:null});}
  catch{store.setState({error:'No se pudo solicitar el permiso de notificaciones. Las alertas siguen visibles en la app.'});}
 };
 const deliver=async(alert:AppAlert)=>{
  if(store.getState().permission!=='granted')return;
  try{await notifier.show(alert,notificationId(alert.key));store.setState({error:null});}
  catch{store.setState({error:'No se pudo mostrar la notificación del sistema. La alerta sigue en la app.'});}
 };
 return {store,refresh,enable,deliver,notifier};
}
