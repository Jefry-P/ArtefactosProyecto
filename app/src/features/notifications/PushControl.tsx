import {useEffect,useState,type FormEvent} from 'react';
import {useStore} from 'zustand';
import {nodeStore} from '../../store';
import {controller} from '../../controller';
import {eventSummary} from '../../ModuleSections';
import {disablePush,enablePush,onPushTap,pushStore,pushSupported,refreshPushStatus,startPush} from './push';
export default function PushControl({onOpenCebo}:{onOpenCebo:()=>void}){
 const state=useStore(pushStore),node=useStore(nodeStore);const [error,setError]=useState(''),[status,setStatus]=useState('');
 useEffect(()=>{void startPush().catch(()=>setError('No se pudo iniciar el servicio push del APK.'));return onPushTap(onOpenCebo);},[]);
 const target=state.target;
 useEffect(()=>{if(!target||node.deviceId!==target.deviceId||!Object.values(node.links).includes('connected'))return;void controller.recover().catch(()=>{});},[target,node.deviceId,node.links.ble,node.links.mqtt]);
 if(!pushSupported())return null;
 const event=target&&node.deviceId===target.deviceId?node.events.find(e=>e.device_id===target.deviceId&&e.message_id===target.eventId):undefined;
 async function action(fn:()=>Promise<unknown>){setError('');try{await fn();}catch(e){setError(e instanceof Error?e.message:'No se completó la operación.');}}
 async function submit(e:FormEvent<HTMLFormElement>){e.preventDefault();const form=e.currentTarget,data=new FormData(form),key=String(data.get('bearer')??'');form.reset();data.delete('bearer');if(node.deviceId)await action(()=>enablePush(String(data.get('url')??'').trim(),key,node.deviceId!));}
 return <section className="card"><p className="eyebrow">SERVIDOR / FIREBASE</p><h2>Push con la app cerrada</h2>
 <p>Registra este teléfono para recibir avisos de Cebo aunque cierres la app por recientes. Necesita Internet y el servidor encendido.</p>
 <p>Nodo: <strong>{node.deviceId??'Conecta primero el nodo por BLE'}</strong></p>
 <form onSubmit={e=>void submit(e)} autoComplete="off"><fieldset disabled={state.busy||!node.deviceId}>
 <label>Dirección HTTPS del servidor<input name="url" type="url" required placeholder="https://IP-DEL-PC:8443"/></label>
 <label>Credencial del nodo<input name="bearer" type="password" required autoComplete="off"/></label>
 <button type="submit">Activar o renovar push</button></fieldset></form>
 <div className="card-actions"><button className="subtle" disabled={state.busy} onClick={()=>void action(disablePush)}>Dar de baja este teléfono</button><button className="subtle" disabled={state.busy} onClick={()=>void action(async()=>{const s=await refreshPushStatus();setStatus(`Push: ${s.channels.push.configured?'configurado':'sin configurar'} · pendientes ${s.channels.push.pending} · último envío ${s.channels.push.last_delivery?.status??'ninguno'}. Webhook: ${s.channels.webhook.configured?'configurado':'sin configurar'} · pendientes ${s.channels.webhook.pending} · último envío ${s.channels.webhook.last_delivery?.status??'ninguno'}.`);})}>Consultar servidor</button></div>
 <p role="status">{state.message}</p>{status&&<p>{status}</p>}{error&&<p className="inline-error" role="alert">{error}</p>}
 <p className="muted">La credencial solo se conserva durante esta sesión. Al abrir de nuevo, vuelve a activarlo para renovar el registro (vence a los 30 días). El registro del servidor sigue activo al cerrar la app. Forzar detención desde los ajustes de Android puede impedir los avisos hasta volver a abrirla.</p>
 {target&&<div className="notice"><strong>Incidente de Cebo</strong><p>Nodo: {target.deviceId} · Evento: {target.eventId}</p>{event?<p>{eventSummary(event)}</p>:<p>{node.deviceId!==target.deviceId?'Conecta el nodo indicado para consultar su historial.':node.gap?'El historial tiene una discontinuidad; el incidente podría haber salido de retención.':'Detalle pendiente de recuperar. Conecta BLE o MQTT y consulta el historial; el push no contiene los detalles del incidente.'}</p>}<button className="subtle" onClick={onOpenCebo}>Abrir Cebo</button></div>}
 </section>;
}
