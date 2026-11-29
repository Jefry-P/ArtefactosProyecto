import {useEffect,useRef,useState,type FormEvent} from 'react';
import {useStore} from 'zustand';
import {nodeStore} from '../../store';
import {runCommand,useAction} from '../../actions';
import {operationAvailable} from '../../protocol';
import {ceboRows} from './model';
import {channelView,fetchChannelStatus,type ChannelView} from './notifications';
import type {NotificationStatusResponse} from '@sentinel/contracts';

// Integration tools for the Cebo screen: a `cebo.stats` request and the status of the external alert
// channels (webhook / push) served by the notifications component. Kept apart from CeboScreen so the
// screen itself only gains one line.
const commandLabels={interrupted:'Interrumpida',sending:'Enviando…',pending:'Pendiente de confirmación',accepted:'Aceptada por el nodo',applied:'Aplicada',rejected:'Rechazada'};
const channelNames={webhook:'Webhook',push:'Push Android'} as const;

function ChannelCard({name,view,inHistory}:{name:keyof typeof channelNames;view:ChannelView;inHistory:boolean|null}){
 return <div className="card">
  <p className="eyebrow">CANAL EXTERNO</p><h3>{channelNames[name]}</h3>
  <dl className="facts">
   <div><dt>Configuración</dt><dd>{view.configured?'Configurado':'Sin configurar'}</dd></div>
   <div><dt>Pendientes</dt><dd>{view.pending}</dd></div>
   <div><dt>Alertas suprimidas</dt><dd>{view.suppressed}</dd></div>
  </dl>
  {view.delivery
   ?<><p><span className={'badge '+(view.delivery.accepted?'good':'warning')}>{view.delivery.label}</span></p>
    <p className="muted">Evento {view.delivery.eventId} · {view.delivery.when}{inHistory!==null&&(inHistory?' · está en el historial de esta pantalla':' · aún no está en el historial local')}</p></>
   :<p className="muted empty-line">{view.configured?'Sin entregas registradas todavía.':'Canal sin configurar: no afirma ninguna entrega.'}</p>}
 </div>;
}

export default function CeboTools(){
 const state=useStore(nodeStore);
 const {busy,run}=useAction(state.setError);
 const [statsId,setStatsId]=useState<string|null>(null);
 const [url,setUrl]=useState('');
 const [token,setToken]=useState('');
 const [auto,setAuto]=useState(false);
 const [loading,setLoading]=useState<'manual'|'auto'|null>(null);
 const [status,setStatus]=useState<{at:number;value:NotificationStatusResponse}|null>(null);
 const [problem,setProblem]=useState<string|null>(null);
 const inFlight=useRef(false),alive=useRef(true);
 useEffect(()=>{alive.current=true;return()=>{alive.current=false;};},[]);

 const deviceId=state.deviceId;
 const statsRequest={operation:'cebo.stats',args:{}} as const;
 const channelLive=state.links.ble==='connected'||state.links.mqtt==='connected';
 const statsAvailable=operationAvailable(state.snapshot,statsRequest);
 const canSend=statsAvailable&&channelLive&&!state.stale&&!busy;
 const command=state.commands.find(c=>c.id===statsId);
 const rows=ceboRows(state.events);

 function requestStats(){
  setStatsId(null);
  void run('stats',signal=>runCommand(statsRequest,{signal,onSent:setStatsId}));
 }
 async function consult(source:'manual'|'auto'){
  if(!deviceId||inFlight.current)return;
  inFlight.current=true;setLoading(source);
  const result=await fetchChannelStatus({baseUrl:url,token,deviceId});
  inFlight.current=false;
  if(!alive.current)return;
  setLoading(null);
  if(result.ok){setStatus({at:Date.now(),value:result.status});setProblem(null);}
  else{setProblem(result.message);setAuto(false);}
 }
 function submit(e:FormEvent<HTMLFormElement>){e.preventDefault();void consult('manual');}
 // Optional refresh every 5 s; stops by itself at the first error so a wrong credential is not retried.
 useEffect(()=>{
  if(!auto||!deviceId)return;
  const timer=setInterval(()=>void consult('auto'),5000);
  return()=>clearInterval(timer);
 // eslint-disable-next-line react-hooks/exhaustive-deps
 },[auto,deviceId,url,token]);

 const webhook=status?channelView(status.value.channels.webhook):null,push=status?channelView(status.value.channels.push):null;
 const known=(id:string|undefined)=>id===undefined?null:rows.some(r=>r.id===id);
 if(!deviceId&&!statsAvailable&&!command)return null;
 return <div className="san-screen" aria-label="Herramientas de integración de Cebo">
  <div className="dashboard-grid">
   {(statsAvailable||command)&&<section className="card"><p className="eyebrow">ORDEN AL NODO</p><h2>Estadísticas</h2>
    <p className="muted">Envía <code>cebo.stats</code>. Las cifras son las mismas de la tabla «Actividad» y llegan por las métricas cada 5 s; aquí se comprueba que el nodo confirma la orden.</p>
    <div className="card-actions"><button disabled={!canSend} aria-busy={busy==='stats'} onClick={requestStats}>Consultar estadísticas</button></div>
    {command&&<p className="notice" role="status">Orden {command.id.slice(0,8)}: {commandLabels[command.status]}{command.error&&` · ${command.error}`}</p>}
   </section>}
   {deviceId&&<section className="card"><p className="eyebrow">SERVIDOR DE NOTIFICACIONES</p><h2>Canales de alerta</h2>
    <form onSubmit={submit} autoComplete="off"><fieldset disabled={!!loading}>
     <label className="field"><span>Dirección de la API de estado</span><input required name="status_url" placeholder="http://127.0.0.1:8443" value={url} onChange={e=>setUrl(e.target.value)} maxLength={256}/></label>
     <label className="field"><span>Credencial del nodo (no se guarda)</span><input required name="status_token" type="password" autoComplete="new-password" value={token} onChange={e=>setToken(e.target.value)} maxLength={512}/></label>
     <div className="card-actions"><button type="submit" aria-busy={loading==='manual'}>Consultar canales</button>
      <label className="field"><span><input type="checkbox" checked={auto} disabled={!status} onChange={e=>setAuto(e.target.checked)}/> Actualizar cada 5 s</span></label></div>
    </fieldset></form>
    {problem&&<div className="error-banner" role="alert"><div><strong>No se pudo consultar</strong><p>{problem}</p></div></div>}
    <p className="muted">«Aceptado» significa que el destino o el proveedor recibió la alerta; no que alguien la leyó. Fuera de este equipo la API debe usar HTTPS.</p>
   </section>}
  </div>
  {status&&webhook&&push&&<div className="dashboard-grid">
   <ChannelCard name="webhook" view={webhook} inHistory={known(status.value.channels.webhook.last_delivery?.event_id)}/>
   <ChannelCard name="push" view={push} inHistory={known(status.value.channels.push.last_delivery?.event_id)}/>
  </div>}
  {status&&<p className="muted">Consultado a las {new Date(status.at).toLocaleTimeString('es')}.</p>}
 </div>;
}
