import {Capacitor} from '@capacitor/core';
import {PushNotifications} from '@capacitor/push-notifications';
import {createStore} from 'zustand/vanilla';
import {pushApi,pushReference,nativePushReference,serverUrl,type PushBinding} from './pushApi';
const supported=Capacitor.getPlatform()==='android';
type Target=NonNullable<ReturnType<typeof pushReference>>;
export const pushStore=createStore<{message:string;busy:boolean;registered:boolean;target:Target|null}>(()=>({message:'Sin activar en esta sesión.',busy:false,registered:false,target:null}));
let binding:PushBinding|null=null,bearer='',token='',started:Promise<void>|null=null;
let serial:Promise<unknown>=Promise.resolve();
const taps=new Set<()=>void>();
function saveTarget(data:unknown,tap:boolean){const target=nativePushReference(data);if(!target)return;pushStore.setState({target,message:'Aviso push recibido. Consulta el incidente en el historial del nodo.'});if(tap)for(const fn of taps)fn();}
function renew(value:string){token=value;const b=binding,key=bearer;if(!b||!key)return;
 serial=serial.catch(()=>{}).then(async()=>{if(binding!==b||bearer!==key)return;try{await pushApi(b,key).register(value);if(binding===b)pushStore.setState({registered:true,message:'Esta instalación está registrada para recibir push.'});}catch(e){if(binding===b)pushStore.setState({registered:false,message:e instanceof Error?e.message:'No se confirmó el registro.'});}});
}
export function startPush(){
 if(!supported)return Promise.resolve();
 if(!started)started=(async()=>{
  await PushNotifications.addListener('registration',t=>renew(t.value));
  await PushNotifications.addListener('registrationError',()=>pushStore.setState({registered:false,message:'Firebase no pudo registrar este teléfono. Revisa su configuración y acceso a Internet.'}));
  await PushNotifications.addListener('pushNotificationReceived',n=>saveTarget(n.data,false));
  await PushNotifications.addListener('pushNotificationActionPerformed',n=>saveTarget(n.notification.data,true));
 })();
 return started;
}
export function onPushTap(fn:()=>void){taps.add(fn);return()=>{taps.delete(fn);};}
export const pushSupported=()=>supported;
export async function enablePush(url:string,key:string,deviceId:string){
 if(!supported)throw new Error('Push requiere el APK Android.');
 if(binding&&(binding.deviceId!==deviceId||binding.url!==serverUrl(url)))throw new Error('Da de baja la instalación actual antes de cambiar de nodo o servidor.');
 pushStore.setState({busy:true});
 try{
  await startPush();let permission=await PushNotifications.checkPermissions();if(permission.receive!=='granted')permission=await PushNotifications.requestPermissions();if(permission.receive!=='granted')throw new Error('Permiso de notificaciones denegado. Puedes habilitarlo en los ajustes de Android.');
  let installationId=localStorage.getItem('sentinel-push-installation');if(!installationId){installationId=crypto.randomUUID();localStorage.setItem('sentinel-push-installation',installationId);}
  const b={url:serverUrl(url),deviceId,installationId};pushApi(b,key);
  const stored=localStorage.getItem('sentinel-push-binding');if(stored&&stored!==JSON.stringify(b))throw new Error('Existe un registro anterior. Usa su nodo y servidor para darlo de baja primero.');
  binding=b;bearer=key;localStorage.setItem('sentinel-push-binding',JSON.stringify(b));
  if(token){renew(token);await serial;}else{pushStore.setState({message:'Solicitando registro a Firebase…'});await PushNotifications.register();}
 }finally{pushStore.setState({busy:false});}
}
export async function disablePush(){
 if(!binding||!bearer)throw new Error('Introduce la dirección y credencial originales y activa el registro antes de darlo de baja.');
 pushStore.setState({busy:true});try{await serial.catch(()=>{});await pushApi(binding,bearer).remove();binding=null;bearer='';localStorage.removeItem('sentinel-push-binding');pushStore.setState({registered:false,message:'Instalación dada de baja en el servidor.'});}finally{pushStore.setState({busy:false});}
}
export async function refreshPushStatus(){if(!binding||!bearer)throw new Error('Activa el registro con tu credencial para consultar el servidor.');return pushApi(binding,bearer).status();}
