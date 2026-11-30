import {decodeNotificationRegistrationRequest,decodeNotificationRegistrationResponse,decodeNotificationUnregistrationResponse,decodeNotificationStatusResponse} from '@sentinel/contracts';
export type PushBinding={url:string;deviceId:string;installationId:string};
export function serverUrl(value:string):string{
 const u=new URL(value);
 if(u.protocol!=='https:'||u.username||u.password||u.search||u.hash||u.pathname!=='/')throw new Error('Usa la dirección HTTPS del servidor, sin ruta ni credenciales.');
 return u.origin;
}
export function pushReference(data:unknown):{deviceId:string;eventId:string}|null{
 if(!data||typeof data!=='object')return null;
 const d=data as Record<string,unknown>,id=/^[A-Za-z0-9._:-]{1,64}$/;
 if(Object.keys(d).sort().join(',')!=='device_id,event_id,route,severity'||d.route!=='cebo'||!['info','warning','critical'].includes(String(d.severity))||typeof d.device_id!=='string'||!id.test(d.device_id)||typeof d.event_id!=='string'||!id.test(d.event_id))return null;
 return {deviceId:d.device_id,eventId:d.event_id};
}
/** Android includes FCM delivery metadata in the tap Intent. Never treat it as event data. */
export function nativePushReference(data:unknown):ReturnType<typeof pushReference>{
 if(!data||typeof data!=='object'||Array.isArray(data))return null;
 const d=data as Record<string,unknown>,fields=['device_id','event_id','route','severity'];
 if(Object.keys(d).some(k=>!fields.includes(k)&&!k.startsWith('google.')&&!k.startsWith('gcm.')&&k!=='collapse_key'&&k!=='from'))return null;
 return pushReference(Object.fromEntries(fields.map(k=>[k,d[k]])));
}
export function pushApi(binding:PushBinding,bearer:string,request:typeof fetch=fetch){
 const base=serverUrl(binding.url);
 if(!/^[A-Za-z0-9._~-]{16,512}$/.test(bearer))throw new Error('Revisa la credencial del servidor.');
 async function call(path:string,method:string,body?:unknown){
  try{
   const response=await request(base+path,{method,headers:{Authorization:`Bearer ${bearer}`,...(body?{'Content-Type':'application/json'}:{})},body:body?JSON.stringify(body):undefined,signal:AbortSignal.timeout(12000),redirect:'error',credentials:'omit',cache:'no-store'});
   if(!response.ok)throw new Error(({401:'Credencial rechazada.',403:'La credencial no corresponde al nodo.',409:'El nodo alcanzó el límite de instalaciones.',503:'Push no está configurado en el servidor.'} as Record<number,string>)[response.status]??'El servidor no confirmó la operación.');
   const text=await response.text();if(new TextEncoder().encode(text).length>4096)throw new Error('Respuesta inválida del servidor.');return text;
  }catch(e){if(e instanceof Error&&['Credencial rechazada.','La credencial no corresponde al nodo.','El nodo alcanzó el límite de instalaciones.','Push no está configurado en el servidor.','El servidor no confirmó la operación.','Respuesta inválida del servidor.'].includes(e.message))throw e;throw new Error('No se pudo contactar al servidor HTTPS. Revisa red, dirección y certificado.');}
 }
 return {
  async register(token:string){const body={device_id:binding.deviceId,installation_id:binding.installationId,platform:'android',token};decodeNotificationRegistrationRequest(JSON.stringify(body),binding.deviceId);const r=decodeNotificationRegistrationResponse(await call('/v1/registrations','POST',body),binding.deviceId);if(r.installation_id!==binding.installationId)throw new Error('Registro no confirmado para esta instalación.');},
  async remove(){const r=decodeNotificationUnregistrationResponse(await call('/v1/registrations/'+encodeURIComponent(binding.installationId),'DELETE'),binding.deviceId);if(r.installation_id!==binding.installationId)throw new Error('Baja no confirmada para esta instalación.');},
  async status(){return decodeNotificationStatusResponse(await call('/v1/status?device_id='+encodeURIComponent(binding.deviceId),'GET'),binding.deviceId);}
 };
}
