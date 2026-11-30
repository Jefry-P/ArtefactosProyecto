import type {AppAlert} from './policy';
import type {PermissionState,SystemNotifier} from './system';
export const CHANNEL='sentinel-cebo-alerts';
type Handle={remove():Promise<void>};
/** The part of the Capacitor LocalNotifications plugin this app uses. */
export interface LocalNotificationsApi{
 checkPermissions():Promise<{display:string}>;
 requestPermissions():Promise<{display:string}>;
 createChannel(channel:{id:string;name:string;description:string;importance:1|2|3|4|5}):Promise<void>;
 schedule(options:{notifications:{id:number;title:string;body:string;channelId:string;extra:Record<string,string>;isExactNotification:boolean}[]}):Promise<unknown>;
 addListener(event:'localNotificationActionPerformed',listener:()=>void):Promise<Handle>;
}
const map=(display:string):PermissionState=>display==='granted'?'granted':display==='denied'?'denied':'prompt';
/**
 * IMPORTANT: `api` is a Capacitor plugin proxy. It answers EVERY property name as a native call, including
 * `then`. It must never be awaited or returned from an async function or Promise (the runtime would look up
 * `api.then`, call a native method that does not exist, and the promise would never settle). Only call its
 * methods and await their results.
 */
export function createNotifier(platform:()=>string,api:LocalNotificationsApi):SystemNotifier{
 return {
  supported:()=>platform()==='android',
  async check(){return map((await api.checkPermissions()).display);},
  async request(){return map((await api.requestPermissions()).display);},
  async show(alert:AppAlert,id:number){
   await api.createChannel({id:CHANNEL,name:'Alertas de Cebo (app abierta)',description:'Avisos locales de actividad sospechosa mientras la app está en uso.',importance:3});
   await api.schedule({notifications:[{id,title:alert.title,body:alert.body,channelId:CHANNEL,extra:{device_id:alert.device_id,event_id:alert.event_id},
    // Immediate alert, not a timed alarm: since plugin 8.3.0 the default (true) sends the person to the
    // "Alarms & reminders" settings screen on Android 12+ whenever exact alarms are not allowed.
    isExactNotification:false}]});
  },
  onTap(listener){
   let handle:Handle|undefined,cancelled=false;
   try{
    api.addListener('localNotificationActionPerformed',()=>listener()).then(h=>{if(cancelled)void h.remove();else handle=h;}).catch(()=>{});
   }catch{/* Tapping simply will not open Cebo; alerts keep working. */}
   return()=>{cancelled=true;void handle?.remove();};
  },
 };
}
