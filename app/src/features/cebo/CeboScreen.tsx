import type {FormEvent} from 'react';
import {useStore} from 'zustand';
import type {V2ServiceState} from '@sentinel/contracts';
import {nodeStore} from '../../store';
import {runCommand,useAction} from '../../actions';
import {PaginatedTable} from '../../Pagination';
import {connectivityConfigured,mqttDiscovery,operationAvailable,type NodeRequest} from '../../protocol';
import {demoMode} from '../demo/flag';
import {ceboRows,whenLabel} from './model';
import CeboTools from './CeboTools';
const serviceLabels={stopped:'Detenido',starting:'Iniciando',running:'En ejecución',error:'Error'};
const service=(s:V2ServiceState)=>s.available?serviceLabels[s.status]:'No disponible';
const interactionLabels:Record<string,string>={connect:'Conexión',access:'Acceso',auth_attempt:'Intento de autenticación',input:'Entrada',disconnect:'Desconexión'};
const suspicionLabels={informational:'Informativo',medium:'Media',high:'Alta'};
const evidenceLabels:Record<string,string>={connection_observed:'Conexión observada',canonical_access:'Acceso canónico',auth_attempt:'Intento de autenticación',input_observed:'Entrada observada',repeated_connections:'Conexiones repetidas',repeated_access:'Accesos repetidos',repeated_auth:'Autenticación repetida',rate_threshold:'Umbral de frecuencia superado',idle_timeout:'Cierre por inactividad',peer_closed:'Cierre por el cliente',capacity_limit:'Límite de capacidad'};
const retryMqtt={operation:'cebo.retry_mqtt',args:{}} as const;
export default function CeboScreen({onProvision}:{onProvision:(opener:HTMLButtonElement,manual?:boolean)=>void}){
 const state=useStore(nodeStore);
 const {busy,run}=useAction(state.setError);
 const p=state.snapshot?.version===2?state.snapshot.payload:null,mod=p?.profile==='cebo'?p.module:null;
 const channelLive=state.links.ble==='connected'||state.links.mqtt==='connected';
 const live=channelLive&&!state.stale&&state.snapshot?.boot_id===state.metadata?.boot_id;
 const configured=connectivityConfigured(live?state.snapshot:null);
 const discovery=mqttDiscovery(live?state.snapshot:null);
 const mqtt=p?.transport.mqtt;
 const canProvision=state.links.ble==='connected';
 const start:NodeRequest={operation:'cebo.start',args:{}};
 const ready=live&&p?.phase==='ready'&&mod!==null;
 const metrics=state.metrics.cebo,values=mod&&metrics&&metrics.version===2&&metrics.payload.scope==='cebo'?metrics.payload.values:null;
 const rows=ceboRows(state.events);
 function command(request:NodeRequest){
  void run(request.operation,signal=>runCommand(request,{signal}));
 }
 function configure(e:FormEvent<HTMLFormElement>){
  e.preventDefault();const data=new FormData(e.currentTarget);
  command({operation:'cebo.configure',args:{http_enabled:true,telnet_enabled:true,max_connections:Number(data.get('max_connections')),idle_timeout_ms:Number(data.get('idle_timeout_ms'))}});
 }
 const banner=demoMode&&<div className="notice" role="status"><strong>Modo demostración.</strong> Los intentos de acceso que ves los genera un nodo simulado dentro de la app.</div>;
 const idle=ready&&!busy,running=mod?.http.status==='running'||mod?.telnet.status==='running';
 const searching=live&&mqtt!=='connected'&&(busy===retryMqtt.operation||discovery==='searching'||
  mqtt==='connecting'||discovery==='idle'&&p?.transport.wifi==='connecting');
 const result=mqtt==='connected'?'Broker MQTT conectado.':
  discovery==='searching'?'Buscando el broker MQTT en la red local…':
  discovery==='found'&&mqtt==='connecting'?'Broker encontrado. Conectando por MQTT…':
  discovery==='idle'&&p?.transport.wifi==='connecting'?'Conectando a Wi-Fi para buscar el broker…':
  busy===retryMqtt.operation?'Solicitando un nuevo intento de conexión MQTT…':
  mqtt==='connecting'?'Conectando al broker MQTT…':
  discovery==='failed'?'No se pudo conectar al broker automáticamente.':
  mqtt==='error'?'No se pudo conectar al broker MQTT.':null;
 return <div className="san-screen" aria-label="Cebo de red local">
  {banner}
  {!mod&&<section className="card"><h2>Cebo de red local</h2>
   <p className="muted">{live?'Selecciona Cebo para preparar los servicios del nodo.':'Conecta por Bluetooth en General para controlar Cebo.'}</p>
   <button onClick={event=>onProvision(event.currentTarget)}>Preparar Cebo</button>
  </section>}
  {mod&&<><section className="card"><div className="section-top"><div><p className="eyebrow">ESTADO REPORTADO POR EL NODO</p><h2>Cebo de red local</h2></div><span className={'badge '+(live?'good':'warning')}>{live?'Actualizado en vivo':'Estado antiguo o sin enlace'}</span></div>
   <dl className="facts"><div><dt>MQTT en nodo</dt><dd>{p?.transport.mqtt}</dd></div><div><dt>Panel HTTP (puerto 80)</dt><dd>{service(mod.http)}</dd></div><div><dt>Telnet (puerto 23)</dt><dd>{service(mod.telnet)}</dd></div><div><dt>Conexiones activas</dt><dd>{mod.active_connections} de {mod.max_connections}</dd></div><div><dt>Tiempo de inactividad</dt><dd>{(mod.idle_timeout_ms/1000).toFixed(0)} s</dd></div></dl>
   {live&&result&&<p className="notice" role="status">
    {searching&&<progress aria-label="Conexión MQTT en curso"/>} {result}
   </p>}
   {live&&configured===true&&mqtt!=='connected'&&(!searching||busy===retryMqtt.operation)&&<div className="card-actions">
    {(operationAvailable(state.snapshot,retryMqtt)||busy===retryMqtt.operation)&&<button disabled={!canProvision||!!busy}
      aria-busy={busy===retryMqtt.operation} onClick={()=>void run(retryMqtt.operation,async signal=>{
       await runCommand(retryMqtt,{channel:'ble',signal});
       await runCommand({operation:'get_state',args:{}},{channel:'ble',signal});
      })}>{discovery==='manual'?'Reintentar conexión MQTT':'Reintentar búsqueda MQTT'}</button>}
    <button className="subtle" disabled={!canProvision||!!busy}
      onClick={event=>onProvision(event.currentTarget,true)}>Introducir URI MQTT manual</button>
    {!canProvision&&<span className="muted">Conecta por Bluetooth en General para cambiar la conectividad.</span>}
   </div>}
   <div className="card-actions"><button disabled={!idle||running||!operationAvailable(state.snapshot,start)} aria-busy={busy==='cebo.start'} onClick={()=>command(start)}>Iniciar Cebo</button><button className="subtle" disabled={!idle||!running} aria-busy={busy==='cebo.stop'} onClick={()=>command({operation:'cebo.stop',args:{}})}>Detener Cebo</button></div>
   {live&&configured!==true&&<p className="muted">{configured===false?'Guarda la configuración de conectividad por BLE para iniciar los servicios.':'Consulta el estado de aprovisionamiento del nodo.'}</p>}
   {live&&configured!==true&&<button onClick={event=>onProvision(event.currentTarget)}>Preparar Cebo</button>}
   <p className="notice">Los servicios son señuelos que solo registran intentos de acceso. Un intento no significa que un puerto haya sido vulnerado.</p>
  </section>
  <div className="dashboard-grid">
   <section className="card"><p className="eyebrow">LÍMITES DEL SEÑUELO</p><h2>Configuración</h2>
    <form key={`${mod.max_connections}-${mod.idle_timeout_ms}`} onSubmit={e=>void configure(e)}><fieldset disabled={!idle}>
     <label className="field"><span>Conexiones simultáneas (1 a 6)</span><input required name="max_connections" type="number" min={1} max={6} step={1} defaultValue={mod.max_connections}/></label>
     <label className="field"><span>Tiempo de inactividad en ms (1000 a 60000)</span><input required name="idle_timeout_ms" type="number" min={1000} max={60000} step={500} defaultValue={mod.idle_timeout_ms}/></label>
     <button type="submit" aria-busy={busy==='cebo.configure'}>Aplicar límites</button></fieldset></form>
    <p className="muted">HTTP y Telnet permanecen activos: el contrato no permite desactivarlos.</p>
   </section>
   {values&&<section className="card"><p className="eyebrow">CONTADORES ACUMULADOS DEL ARRANQUE</p><h2>Actividad</h2>
    <PaginatedTable label="Actividad de Cebo" rows={[['HTTP',values.http],['Telnet',values.telnet]] as const}
      headers={['Servicio','Conexiones','Accesos','Autenticación','Entradas','Alertas']}>
     {([serviceName,stats])=><tr key={serviceName}><td>{serviceName}</td><td>{stats.connections}</td><td>{stats.accesses}</td><td>{stats.auth_attempts}</td><td>{stats.inputs}</td><td>{stats.alerts}</td></tr>}
    </PaginatedTable>
    <p className="muted">Conexiones rechazadas por capacidad: {values.rejected_connections}. Alertas totales: {values.alerts}.</p>
   </section>}
  </div></>}
  {rows.length>0&&<section className="card"><p className="eyebrow">HISTORIAL RECIBIDO DEL NODO</p><h2>Intentos de acceso</h2>
   <PaginatedTable key={state.deviceId} label="Intentos de acceso" rows={rows}
     headers={['Fecha y hora','IP de origen','Servicio y puerto','Tipo','Sospecha','Origen']}>
    {r=><tr key={r.id}>
     <td>{whenLabel(r)}</td><td>{r.ip}</td><td>{r.protocol==='http'?'HTTP':'Telnet'} · puerto {r.port}{r.path&&<small>Ruta {r.path}</small>}</td>
     <td>{interactionLabels[r.interaction]??r.interaction}{r.count>1&&<small>{r.count} en {(r.windowMs/1000).toFixed(0)} s</small>}</td>
     <td><span className={'badge '+(r.severity==='critical'?'warning':r.severity==='warning'?'warning':'')}>{suspicionLabels[r.suspicion]}</span><small>{r.evidence.map(code=>evidenceLabels[code]??code).join(' · ')}</small></td>
     <td><span className={'badge '+(r.origin==='simulated'?'warning':'good')}>{r.origin==='simulated'?'Simulado':'Real'}</span></td></tr>}
   </PaginatedTable>
   <p className="muted">El contrato no incluye usuarios ni contraseñas, por eso no se muestran. La IP de origen es la observada por el nodo, no una identificación del responsable.</p>
  </section>}
  <CeboTools key={state.deviceId}/>
 </div>;
}
