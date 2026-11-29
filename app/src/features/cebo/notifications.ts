// Client for the notifications component's status API (contracts/notifications.md): GET /v1/status.
// Pure logic, no React and no storage. The node credential lives only in the caller's memory and is
// never written to a message, a log or the error text. Replies are validated with the shared contract.
import {decodeNotificationStatusResponse,type NotificationChannelStatus,type NotificationDeliveryError,type NotificationStatusResponse} from '@sentinel/contracts';

const MAX_BODY_BYTES=4096;
const LOOPBACK=new Set(['localhost','127.0.0.1','[::1]']);
const TOKEN=/^[\x21-\x7e]{1,512}$/;

export type BaseUrl={ok:true;origin:string}|{ok:false;message:string};
const bad=(message:string):{ok:false;message:string}=>({ok:false,message});

/** Accepts only a server origin. Plain HTTP is allowed solely for this same machine. */
export function parseBaseUrl(raw:string):BaseUrl{
 let url:URL;
 try{url=new URL(raw.trim());}catch{return bad('Escribe una dirección completa, por ejemplo http://127.0.0.1:8443.');}
 if(url.protocol!=='https:'&&url.protocol!=='http:')return bad('La dirección debe empezar por https:// (o http:// solo para este equipo).');
 if(url.username||url.password)return bad('No escribas credenciales dentro de la dirección.');
 if(url.search||url.hash||(url.pathname!==''&&url.pathname!=='/'))return bad('Escribe solo el servidor y el puerto, sin ruta ni parámetros.');
 if(url.protocol==='http:'&&!LOOPBACK.has(url.hostname))return bad('Fuera de este equipo la API debe usar HTTPS: la credencial viajaría sin cifrar.');
 return {ok:true,origin:url.origin};
}

export type StatusOutcome={ok:true;status:NotificationStatusResponse}|{ok:false;message:string};
export type StatusRequest={baseUrl:string;token:string;deviceId:string;fetchImpl?:typeof fetch;timeoutMs?:number};

const httpMessages:Record<number,string>={
 400:'El servidor rechazó la consulta.',
 401:'La credencial no es válida para este servidor.',
 403:'La credencial no pertenece a este nodo.',
 404:'Esa dirección no es la API de estado (¿falta el puerto?).',
};

export async function fetchChannelStatus(request:StatusRequest):Promise<StatusOutcome>{
 const base=parseBaseUrl(request.baseUrl);
 if(!base.ok)return base;
 if(!TOKEN.test(request.token))return bad('Escribe la credencial del nodo (sin espacios).');
 const timeoutMs=request.timeoutMs??8000;
 const controller=new AbortController();
 const timer=setTimeout(()=>controller.abort(),timeoutMs);
 let response:Response;
 try{
  response=await (request.fetchImpl??fetch)(`${base.origin}/v1/status?device_id=${encodeURIComponent(request.deviceId)}`,{
   method:'GET',headers:{authorization:`Bearer ${request.token}`,accept:'application/json'},
   cache:'no-store',credentials:'omit',redirect:'error',referrerPolicy:'no-referrer',signal:controller.signal});
 }catch{
  clearTimeout(timer);
  return bad(controller.signal.aborted?`Sin respuesta en ${Math.round(timeoutMs/1000)} s.`
   :'No se pudo conectar. Revisa la dirección, que el servicio esté en marcha y que el origen de esta app esté permitido (CORS).');
 }
 try{
  if(!response.ok)return bad(httpMessages[response.status]??(response.status>=500?`El servicio de notificaciones falló (código ${response.status}).`:`Respuesta inesperada (código ${response.status}).`));
  const declared=Number(response.headers.get('content-length'));
  if(Number.isFinite(declared)&&declared>MAX_BODY_BYTES)return bad('La respuesta es demasiado grande para ser la API de estado.');
  const text=await response.text();
  if(new TextEncoder().encode(text).length>MAX_BODY_BYTES)return bad('La respuesta es demasiado grande para ser la API de estado.');
  // The contract check also binds the reply to this node: another node's data is rejected.
  return {ok:true,status:decodeNotificationStatusResponse(text,request.deviceId)};
 }catch{
  return bad('La respuesta no cumple el contrato de notificaciones.');
 }finally{clearTimeout(timer);}
}

export const deliveryErrorLabels:Record<NotificationDeliveryError,string>={
 provider_unavailable:'Destino o proveedor no disponible',
 provider_rejected:'Rechazado por el destino o proveedor',
 invalid_registration:'Instalación o token inválido',
 rate_limited:'Límite de frecuencia del destino',
 expired:'Venció o se descartó por cola llena',
 internal_error:'Error interno del servicio',
};

export type ChannelView={
 configured:boolean;pending:number;suppressed:number;
 delivery:null|{accepted:boolean;label:string;eventId:string;when:string};
};
/** Honest wording: "accepted" means the destination/provider took it, never that anyone read it. */
export function channelView(channel:NotificationChannelStatus):ChannelView{
 const d=channel.last_delivery;
 let delivery:ChannelView['delivery']=null;
 if(d){
  const date=new Date(d.timestamp);
  delivery={accepted:d.status==='provider_accepted',eventId:d.event_id,
   label:d.status==='provider_accepted'?'Aceptado por el destino o proveedor (no implica lectura)':`Falló: ${deliveryErrorLabels[d.error]}`,
   when:Number.isNaN(date.getTime())?d.timestamp:date.toLocaleString('es')};
 }
 return {configured:channel.configured,pending:channel.pending,suppressed:channel.suppressed,delivery};
}
