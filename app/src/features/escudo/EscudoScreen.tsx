import {useEffect,useState} from 'react';
import {useStore} from 'zustand';
import type {V2DetectionEvidence,V2Detector,V2Network,V2Ssid} from '@sentinel/contracts';
import {nodeStore} from '../../store';
import {controller} from '../../controller';
import {Pagination,PaginatedTable} from '../../Pagination';
import type {NodeRequest} from '../../protocol';
import {createEscudoSession,detectorLabels,ssidLabel,detections,type Sample} from './model';
import './escudo.css';
import UsbHistory from './UsbHistory';
export const escudoSession=createEscudoSession(controller);
const captureLabels={stopped:'Detenida',starting:'Iniciando',running:'En ejecución',paused:'En pausa',error:'Error'};
const scanLabels={idle:'Sin escanear',running:'Escaneando',complete:'Completado',error:'Error'};
const pauseLabels={none:'Sin pausa',ble_sync:'Sincronización BLE',channel_hop:'Recorrido de canales',target_change:'Cambio de objetivo',resource_error:'Error de recursos',stopped:'Captura detenida'};
const evidenceLabels:Record<V2DetectionEvidence[number],string>={deauth_rate:'Frecuencia de desautenticación',disassoc_rate:'Frecuencia de desasociación',disconnect_sequence:'Secuencia de desconexiones',same_ssid:'Mismo SSID',different_bssid:'BSSID diferente',channel_change:'Cambio de canal',rssi_change:'Cambio de señal',security_downgrade:'Seguridad reducida',pmf_change:'Cambio de PMF',unsolicited_probe_response:'Respuesta probe no solicitada',multiple_ssids:'Varios SSID',passive_only:'Observación exclusivamente pasiva'};
const statusLabels={interrupted:'Interrumpida',sending:'Enviando',pending:'Pendiente de confirmación',accepted:'Aceptada; esperando aplicación',applied:'Aplicada por el nodo',rejected:'Rechazada por el nodo'};
type SelectionAttempt={bssid:string;id:string|null;sending:boolean;error:string|null;at:number};
type Action='activate'|'start'|'start-target'|'stop'|'idle'|'refresh';
const sameSsid=(a:V2Ssid,b:V2Ssid)=>typeof a==='string'?a===b:typeof b!=='string'&&a.value===b.value;
function ActivityChart({samples}:{samples:Sample[]}){
 const max=Math.max(1,...samples.flatMap(s=>[s.values.beacons,s.values.deauth,s.values.disassoc]));
 const colors={beacons:'#087f8c',deauth:'#b74b00',disassoc:'#6554c0'};
 return <div className="escudo-chart"><svg viewBox="0 0 600 150" role="img" aria-label={`Tramas acumuladas, escala de 0 a ${max}`}><text x="5" y="15" fill="currentColor">{max}</text><text x="5" y="140" fill="currentColor">0</text>{(Object.keys(colors) as (keyof typeof colors)[]).map(key=><g key={key}><polyline fill="none" stroke={colors[key]} strokeWidth="3" points={samples.map((s,i)=>`${40+i*550/Math.max(1,samples.length-1)},${135-s.values[key]*110/max}`).join(' ')}/>{samples.map((s,i)=><circle key={s.id} cx={40+i*550/Math.max(1,samples.length-1)} cy={135-s.values[key]*110/max} r="3" fill={colors[key]}><title>{key}: {s.values[key]} · uptime {s.uptime/1000}s</title></circle>)}</g>)}</svg><p className="muted">Beacon · Deauth · Disassoc (turquesa, naranja, violeta). Contadores acumulados del firmware; pueden reiniciarse al comenzar una captura. Hasta 60 muestras; no son tasas por segundo.</p></div>;
}
export default function EscudoScreen(){
 const state=useStore(nodeStore),view=useStore(escudoSession.view);
 const [sending,setSending]=useState<Action|null>(null),[lastAction,setLastAction]=useState<{action:Action;id:string}|null>(null);
 const [lastId,setLastId]=useState<string|null>(null),[filter,setFilter]=useState<V2Detector|'all'>('all');
 const [recovering,setRecovering]=useState(false);
 const p=state.snapshot?.version===2?state.snapshot.payload:null,mod=p?.profile==='escudo'?p.module:null;
 const live=state.links.ble==='connected'&&!state.stale&&state.snapshot?.boot_id===state.metadata?.boot_id;
 const [selection,setSelection]=useState<SelectionAttempt|null>(null);
 useEffect(()=>setSelection(null),[state.deviceId,state.metadata?.boot_id,view.scanId]);
 const selectionCommand=state.commands.find(c=>c.id===selection?.id);
 const last=state.commands.find(c=>c.id===lastId);
 const isPending=(c:typeof last)=>!!c&&c.boot===state.metadata?.boot_id&&performance.now()-c.at<15000&&['sending','pending','accepted'].includes(c.status);
 const pending=state.commands.some(c=>['set_mode','escudo.select_target','escudo.capture_start','escudo.capture_stop'].includes(c.operation)&&isPending(c));
 const actionCommand=state.commands.find(c=>c.id===lastAction?.id);
 const actionBusy=(action:Action)=>sending===action||(lastAction?.action===action&&isPending(actionCommand));
 const recovery=[...state.commands].reverse().find(c=>c.operation==='read_events'&&c.boot===state.metadata?.boot_id);
 const recoveryPending=recovering||isPending(recovery);
 const ready=live&&p?.phase==='ready'&&!!mod&&!sending&&!selection?.sending&&!pending;
 const scanReady=ready&&!view.scanning&&!view.loadingMore&&mod.scan_status!=='running';
 const catalogReady=scanReady&&mod.scan_status==='complete'&&view.scanId===mod.scan_id;
 const monitoring=state.snapshot?.boot_id===state.metadata?.boot_id&&
  (mod?.capture_status==='running'||mod?.capture_status==='paused');
 const incidents=monitoring?detections(state.events).flatMap(event=>{
  if(event.version!==2||event.payload.name!=='escudo.detection')return [];
  const detection=event.payload;
  return filter==='all'||detection.details.detector===filter?[{event,detection}]:[];
 }):[];
 const metric=view.samples.at(-1),values=metric?.values;
 async function run(action:Action,request:NodeRequest){
  setSending(action);state.setError(null);
  try{const id=await controller.send(request,'ble');setLastAction({action,id});setLastId(id);}
  catch(e){state.setError(e instanceof Error?e.message:'No se pudo enviar por BLE.');}
  finally{setSending(null);}
 }
 async function recoverHistory(){
  setRecovering(true);
  try{await controller.recover('ble');}
  catch{state.setError('No se pudo recuperar el historial; reconecta BLE.');}
  finally{setRecovering(false);}
 }
 async function selectNetwork(network:V2Network){
  const attempt:SelectionAttempt={bssid:network.bssid,id:null,sending:true,error:null,at:performance.now()};
  setSelection(attempt);state.setError(null);
  try{
   const id=await controller.send({operation:'escudo.select_target',args:{ssid:network.ssid,bssid:network.bssid,channel:network.channel}},'ble');
   setLastId(id);setSelection(current=>current===attempt?{...attempt,id,sending:false}:current);
  }catch(e){
   const error=e instanceof Error?e.message:'No se pudo confirmar la selección. Actualiza el estado antes de reintentar.';
   state.setError(error);setSelection(current=>current===attempt?{...attempt,sending:false,error}:current);
  }
 }
 return <section className="escudo-screen" aria-label="Escudo Pasivo">
  <section className="card"><div className="section-top"><div><p className="eyebrow">OBSERVACIÓN PASIVA · BLE</p><h2>Escudo Pasivo</h2></div><span className={'badge '+(live?'good':'warning')}>{live?'BLE · estado actual':'Sin estado BLE actual'}</span></div>
   <p>Descubre redes de 2.4 GHz y monitorea un objetivo autorizado. El nodo no se conecta a la red observada ni utiliza MQTT en este modo. Para conectar BLE o sincronizar la hora, abre la sección General.</p>
   {!mod&&<button aria-busy={actionBusy('activate')} disabled={!live||!!sending||pending||p?.phase==='transitioning'} onClick={()=>void run('activate',{operation:'set_mode',args:{mode:'escudo'}})}>Activar Escudo</button>}
   {mod&&<><div className="escudo-stats"><div><span>Escaneo</span><strong>{view.scanning?'Escaneando':scanLabels[mod.scan_status]}</strong></div><div><span>Captura</span><strong>{captureLabels[mod.capture_status]}</strong></div><div><span>Canal observado</span><strong>{mod.coverage.channel??'—'}</strong></div></div>
    <h3>Objetivo confirmado</h3><p>{mod.target?<>{ssidLabel(mod.target.ssid)} · {mod.target.bssid} · canal {mod.target.channel}</>:'Selecciona una red del catálogo.'}</p>
    <div className="card-actions"><button aria-busy={actionBusy('start')} disabled={!scanReady||!mod.target||!p?.capabilities.capture||!['stopped','error'].includes(mod.capture_status)} onClick={()=>void run('start',{operation:'escudo.capture_start',args:{}})}>Iniciar monitoreo</button><button className="subtle" aria-busy={actionBusy('stop')} disabled={!ready||!p?.capabilities.capture||mod.capture_status==='stopped'} onClick={()=>void run('stop',{operation:'escudo.capture_stop',args:{}})}>Detener monitoreo</button><button className="subtle" aria-busy={actionBusy('idle')} disabled={!ready} onClick={()=>void run('idle',{operation:'set_mode',args:{mode:'idle'}})}>Volver a reposo</button></div>
   </>}
   <p className="notice" role="status">{sending||selection?.sending?'Enviando por BLE; esperando confirmación del nodo.':last?`${last.operation}: ${statusLabels[last.status]}${last.error?` · ${last.error}`:''}`:'Las acciones se confirman mediante ACK y estado del ESP32.'}</p>
   {pending&&<p className="muted">Hay una orden pendiente. Consulta el estado antes de repetirla. Si el resultado no llega, reconecta BLE para reconciliar. Tras 15 s se permite reintentar; eso no confirma la orden anterior.</p>}
   <button className="subtle" aria-busy={actionBusy('refresh')} disabled={!!sending||actionBusy('refresh')||state.links.ble!=='connected'} onClick={()=>void run('refresh',{operation:'get_state',args:{}})}>Actualizar estado del Escudo</button>
  </section>
  <section className="card"><div className="section-top"><h2>Redes cercanas</h2><button aria-busy={view.scanning} disabled={!scanReady} onClick={escudoSession.scanNetworks}>Escanear redes</button></div><p className="muted">Un SSID repetido puede ser legítimo: no implica un ataque. Cambiar objetivo requiere confirmación; la captura y su estado se consultan de nuevo.</p>
   {(view.scanning||view.error)&&<p className="notice" role="status">{view.scanning?'Escaneo y consulta de redes en curso.':view.error}</p>}
   {!view.loaded&&!view.scanning&&!view.error&&<p className="empty-line">Escanea para obtener el catálogo de redes por BLE.</p>}
   {view.loaded&&!view.scanning&&view.networks.length===0&&<p className="empty-line">El escaneo no encontró redes. Puedes volver a escanear.</p>}
   {view.networks.length>0&&<Pagination key={JSON.stringify([state.deviceId,state.metadata?.boot_id,view.scanId])} label="Redes cercanas" rows={view.networks} pageSize={4}>
    {networks=><div className="escudo-networks">{networks.map(n=>{
    const selected=!!mod?.target&&mod.target.bssid===n.bssid&&mod.target.channel===n.channel&&sameSsid(mod.target.ssid,n.ssid);
    const attempt=selection?.bssid===n.bssid?selection:null;
    const rejected=!!attempt&&selectionCommand?.status==='rejected';
    const waiting=!!attempt&&!selected&&!attempt.error&&!rejected;
    const delayed=waiting&&performance.now()-attempt.at>=15000;
    const active=selected&&mod?.capture_status==='running';
    const feedback=selected
     ? !live?'Objetivo de la última actualización. Reconecta BLE para consultar su estado.'
      :active?'Monitoreo activo en esta red. Puedes revisar la actividad de radio más abajo.'
      :mod?.capture_status==='paused'?'Red seleccionada. El monitoreo está en pausa; consulta la cobertura.'
      :mod?.capture_status==='starting'?'Red seleccionada. El nodo está iniciando el monitoreo.'
      :'Red seleccionada y confirmada por la ESP32. Siguiente paso: iniciar monitoreo.'
     :attempt?.error?attempt.error
     :rejected?`La ESP32 rechazó esta selección (${selectionCommand?.error??'sin detalle'}). El objetivo anterior se conserva.`
     :delayed?'Aún no hay confirmación. Actualiza el estado o reconecta BLE antes de reintentar.'
     :waiting?selectionCommand?.status==='applied'?'Orden aplicada; esperando el estado del nodo.':'Seleccionando red… Esperando confirmación de la ESP32.'
     :null;
    return <article className={'escudo-network'+(selected?' is-selected':'')+(waiting?' is-pending':'')} key={n.bssid} aria-label={`Red ${ssidLabel(n.ssid)} · ${n.bssid}`} aria-busy={waiting&&!delayed}>
     <div className="section-top"><h3>{ssidLabel(n.ssid)}</h3>{selected&&<span className={'badge '+(live?'good':'warning')}>{live?'✓ Seleccionada':'Selección anterior'}</span>}</div>
     <p>{n.bssid} · canal {n.channel} · {n.rssi} dBm</p><p className="muted">Seguridad: {n.auth} · cifrado: {n.cipher} · PMF: {n.pmf}</p>
     <button aria-busy={waiting&&!delayed} disabled={!catalogReady||selected||waiting&&!delayed} aria-label={selected?`Red seleccionada ${n.bssid}`:`Seleccionar ${n.bssid}`} onClick={()=>void selectNetwork(n)}>{selected?'Red seleccionada':waiting&&!delayed?'Seleccionando…':attempt?'Reintentar selección':'Seleccionar red'}</button>
     {feedback&&<p className={'escudo-selection-feedback '+(selected?'confirmed':rejected||attempt?.error?'failed':'')} role="status" aria-live="polite">{feedback}</p>}
     {selected&&live&&['stopped','error'].includes(mod!.capture_status)&&<button className="escudo-next-action" aria-busy={actionBusy('start-target')} disabled={!scanReady||!p?.capabilities.capture} onClick={()=>void run('start-target',{operation:'escudo.capture_start',args:{}})}>Iniciar monitoreo de esta red</button>}
    </article>;
   })}</div>}
   </Pagination>}
   {view.next&&<button aria-busy={view.loadingMore} disabled={!catalogReady} onClick={escudoSession.loadMore}>Cargar más redes</button>}
  </section>
  {monitoring&&<><div className="dashboard-grid"><section className="card"><h2>Actividad de radio</h2>{values?<><p>Beacon: {values.beacons} · Deauth: {values.deauth} · Disassoc: {values.disassoc}</p><ActivityChart samples={view.samples}/><p className="muted">Última muestra: uptime {metric!.uptime/1000} s · intervalo declarado {metric!.interval/1000} s. {live?'':'Datos anteriores; sin enlace actual.'}</p></>:<p>Esperando métricas BLE del arranque actual.</p>}</section>
   <section className="card"><h2>Volumen de alertas</h2><p className="muted">Contadores del firmware en la última muestra; el historial puede contener otros arranques.</p>{Object.entries(detectorLabels).map(([key,label])=>{const count=values?.alerts[key as V2Detector]??0;return <div className="escudo-bar" key={key}><span>{label}</span><strong>{values?count:'—'}</strong><meter min="0" max={Math.max(1,...Object.values(values?.alerts??{}))} value={count} aria-label={label}/></div>;})}</section></div>
  <section className="card"><h2>Cobertura y recuperación</h2>{mod&&<p>{pauseLabels[mod.coverage.pause_reason]} · duración reportada {mod.coverage.duration_ms/1000} s · tramas descartadas {mod.coverage.dropped_frames} · eventos descartados {mod.coverage.dropped_events}.</p>}{values&&<p>Captura acumulada: {values.coverage_ms/1000} s · pausas acumuladas: {values.paused_ms/1000} s.</p>}<p className="muted">La radio observa un canal a la vez. Las pausas BLE y los recorridos de canales dejan intervalos sin observación; ausencia de alertas no certifica seguridad.</p><p>Cursor confirmado: {state.cursor}. Historial local limitado a 256 eventos por nodo. Al reconectar, se recuperan páginas y se deduplican eventos.</p>{state.gap&&<p className="notice" role="status">Hay huecos o eventos sobrescritos. Rango retenido del nodo: {state.gap.retained_from}–{state.gap.retained_to}.</p>}{recovery&&<p role="status">Recuperación: {statusLabels[recovery.status]}{recovery.error?` · ${recovery.error}`:''}</p>}<button aria-busy={recoveryPending} disabled={!!sending||recoveryPending||state.links.ble!=='connected'} onClick={()=>void recoverHistory()}>Sincronizar historial por BLE</button>
  </section>
  <section className="card"><div className="section-top"><h2>Incidentes e indicios</h2><label>Detector <select value={filter} onChange={e=>setFilter(e.target.value as V2Detector|'all')}><option value="all">Todos</option>{Object.entries(detectorLabels).map(([value,label])=><option key={value} value={value}>{label}</option>)}</select></label></div><p className="notice">Son indicios heurísticos, no ataques confirmados. Karma solo puede inferirse cuando hay evidencia pasiva observable; no es una detección concluyente.</p>
   {incidents.length?<PaginatedTable key={`${state.deviceId}:${filter}`} label="Incidentes e indicios" rows={incidents}
     headers={['Indicio / origen','Red / canal','Tiempo / calidad','Evidencia']}>
    {({event:e,detection})=>{
     const d=detection.details;
     return <tr key={e.message_id}>
      <td>{detectorLabels[d.detector]}<small>{detection.origin==='simulated'?'Simulado':'Real'} · sospecha {d.suspicion} · {detection.severity}</small></td>
      <td>{ssidLabel(d.ssid)}<small>{d.bssid} · canal {d.channel} · {d.rssi} dBm</small></td>
      <td>{e.timestamp?new Date(e.timestamp).toLocaleString():`Uptime ${e.uptime_ms/1000} s`}<small>{e.time_quality} · {e.boot_id}{e.boot_id!==state.metadata?.boot_id?' · otro arranque':''}</small></td>
      <td><details><summary>Ver evidencia ({d.evidence.length})</summary><ul>{d.evidence.map(item=><li key={item}>{evidenceLabels[item]}</li>)}</ul><p>{d.count} observaciones / {d.window_ms/1000} s</p><p>{d.auth} · {d.cipher} · PMF {d.pmf}</p>{d.related_bssid&&<p>BSSID relacionado: {d.related_bssid}</p>}<small>Evento #{detection.journal_seq} · {e.message_id}</small></details></td>
     </tr>;
    }}
   </PaginatedTable>:<p>{filter==='all'?'No hay incidentes registrados. Un catálogo con SSID duplicados no se convierte en incidente.':'No hay incidentes para este detector.'}</p>}
  </section></>}
  <section className="card"><UsbHistory/></section>
 </section>;
}
