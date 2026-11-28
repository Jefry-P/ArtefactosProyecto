import {useState,type FormEvent} from 'react';
import {useStore} from 'zustand';
import type {V2ServiceState} from '@sentinel/contracts';
import {nodeStore} from '../../store';
import {controller} from '../../controller';
import type {NodeRequest} from '../../protocol';
import {demoMode} from '../demo/flag';
import {ceboRows,whenLabel} from './model';
import CeboTools from './CeboTools';
const serviceLabels={stopped:'Detenido',starting:'Iniciando',running:'En ejecución',error:'Error'};
const service=(s:V2ServiceState)=>s.available?serviceLabels[s.status]:'No disponible';
const interactionLabels:Record<string,string>={connect:'Conexión',access:'Acceso',auth_attempt:'Intento de autenticación',input:'Entrada',disconnect:'Desconexión'};
const suspicionLabels={informational:'Informativo',medium:'Media',high:'Alta'};
const evidenceLabels:Record<string,string>={connection_observed:'Conexión observada',canonical_access:'Acceso canónico',auth_attempt:'Intento de autenticación',input_observed:'Entrada observada',repeated_connections:'Conexiones repetidas',repeated_access:'Accesos repetidos',repeated_auth:'Autenticación repetida',rate_threshold:'Umbral de frecuencia superado',idle_timeout:'Cierre por inactividad',peer_closed:'Cierre por el cliente',capacity_limit:'Límite de capacidad'};
export default function CeboScreen(){
 const state=useStore(nodeStore);
 const [busy,setBusy]=useState(false);
 const p=state.snapshot?.version===2?state.snapshot.payload:null,mod=p?.profile==='cebo'?p.module:null;
 const channelLive=state.links.ble==='connected'||state.links.mqtt==='connected';
 const live=channelLive&&!state.stale&&state.snapshot?.boot_id===state.metadata?.boot_id;
 const ready=live&&p?.phase==='ready'&&mod!==null;
 const metrics=state.metrics.cebo,values=metrics&&metrics.version===2&&metrics.payload.scope==='cebo'?metrics.payload.values:null;
 const rows=ceboRows(state.events).slice(0,20);
 async function run(request:NodeRequest){
  setBusy(true);state.setError(null);
  try{await controller.send(request);}
  catch(e){state.setError(e instanceof Error?e.message:'No se pudo completar la operación.');}
  finally{setBusy(false);}
 }
 async function configure(e:FormEvent<HTMLFormElement>){
  e.preventDefault();const data=new FormData(e.currentTarget);
  await run({operation:'cebo.configure',args:{http_enabled:true,telnet_enabled:true,max_connections:Number(data.get('max_connections')),idle_timeout_ms:Number(data.get('idle_timeout_ms'))}});
 }
 const banner=demoMode&&<div className="notice" role="status"><strong>Modo demostración.</strong> Los intentos de acceso que ves los genera un nodo simulado dentro de la app.</div>;
 if(!mod)return <><section className="card san-screen" aria-label="Cebo de red local">{banner}<h2>Cebo de red local</h2><p className="muted">{state.snapshot?'Modo detenido. Selecciona el perfil Cebo en la pestaña General; el contenido aparece cuando el nodo confirma el cambio.':'Conecta un nodo para ver esta sección.'}</p></section><CeboTools/></>;
 const idle=ready&&!busy,running=mod.http.status==='running'||mod.telnet.status==='running';
 return <div className="san-screen" aria-label="Cebo de red local">
  {banner}
  <section className="card"><div className="section-top"><div><p className="eyebrow">ESTADO REPORTADO POR EL NODO</p><h2>Cebo de red local</h2></div><span className={'badge '+(live?'good':'warning')}>{live?'Actualizado en vivo':'Estado antiguo o sin enlace'}</span></div>
   <dl className="facts"><div><dt>Panel HTTP (puerto 80)</dt><dd>{service(mod.http)}</dd></div><div><dt>Telnet (puerto 23)</dt><dd>{service(mod.telnet)}</dd></div><div><dt>Conexiones activas</dt><dd>{mod.active_connections} de {mod.max_connections}</dd></div><div><dt>Tiempo de inactividad</dt><dd>{(mod.idle_timeout_ms/1000).toFixed(0)} s</dd></div></dl>
   <div className="card-actions"><button disabled={!idle||running} onClick={()=>void run({operation:'cebo.start',args:{}})}>Iniciar Cebo</button><button className="subtle" disabled={!idle||!running} onClick={()=>void run({operation:'cebo.stop',args:{}})}>Detener Cebo</button></div>
   <p className="notice">Los servicios son señuelos que solo registran intentos de acceso. Un intento no significa que un puerto haya sido vulnerado.</p>
  </section>
  <div className="dashboard-grid">
   <section className="card"><p className="eyebrow">LÍMITES DEL SEÑUELO</p><h2>Configuración</h2>
    <form key={`${mod.max_connections}-${mod.idle_timeout_ms}`} onSubmit={e=>void configure(e)}><fieldset disabled={!idle}>
     <label className="field"><span>Conexiones simultáneas (1 a 6)</span><input required name="max_connections" type="number" min={1} max={6} step={1} defaultValue={mod.max_connections}/></label>
     <label className="field"><span>Tiempo de inactividad en ms (1000 a 60000)</span><input required name="idle_timeout_ms" type="number" min={1000} max={60000} step={500} defaultValue={mod.idle_timeout_ms}/></label>
     <button type="submit">Aplicar límites</button></fieldset></form>
    <p className="muted">HTTP y Telnet permanecen activos: el contrato no permite desactivarlos.</p>
   </section>
   <section className="card"><p className="eyebrow">CONTADORES ACUMULADOS DEL ARRANQUE</p><h2>Actividad</h2>
    {values?<div className="table-scroll"><table><thead><tr><th>Servicio</th><th>Conexiones</th><th>Accesos</th><th>Autenticación</th><th>Entradas</th><th>Alertas</th></tr></thead><tbody>
      <tr><td>HTTP</td><td>{values.http.connections}</td><td>{values.http.accesses}</td><td>{values.http.auth_attempts}</td><td>{values.http.inputs}</td><td>{values.http.alerts}</td></tr>
      <tr><td>Telnet</td><td>{values.telnet.connections}</td><td>{values.telnet.accesses}</td><td>{values.telnet.auth_attempts}</td><td>{values.telnet.inputs}</td><td>{values.telnet.alerts}</td></tr></tbody></table></div>
     :<p className="muted empty-line">Sin métricas todavía. Aparecen cuando el Cebo está en ejecución.</p>}
    {values&&<p className="muted">Conexiones rechazadas por capacidad: {values.rejected_connections}. Alertas totales: {values.alerts}.</p>}
   </section>
  </div>
  <section className="card"><p className="eyebrow">HISTORIAL RECIBIDO DEL NODO</p><h2>Intentos de acceso</h2>
   {rows.length?<div className="table-scroll"><table><thead><tr><th>Fecha y hora</th><th>IP de origen</th><th>Servicio y puerto</th><th>Tipo</th><th>Sospecha</th><th>Origen</th></tr></thead><tbody>{rows.map(r=><tr key={r.id}>
     <td>{whenLabel(r)}</td><td>{r.ip}</td><td>{r.protocol==='http'?'HTTP':'Telnet'} · puerto {r.port}{r.path&&<small>Ruta {r.path}</small>}</td>
     <td>{interactionLabels[r.interaction]??r.interaction}{r.count>1&&<small>{r.count} en {(r.windowMs/1000).toFixed(0)} s</small>}</td>
     <td><span className={'badge '+(r.severity==='critical'?'warning':r.severity==='warning'?'warning':'')}>{suspicionLabels[r.suspicion]}</span><small>{r.evidence.map(code=>evidenceLabels[code]??code).join(' · ')}</small></td>
     <td><span className={'badge '+(r.origin==='simulated'?'warning':'good')}>{r.origin==='simulated'?'Simulado':'Real'}</span></td></tr>)}</tbody></table></div>
    :<p className="muted empty-line">Sin intentos de acceso registrados.</p>}
   <p className="muted">Se muestran los 20 más recientes. El contrato no incluye usuarios ni contraseñas, por eso no se muestran. La IP de origen es la observada por el nodo, no una identificación del responsable.</p>
  </section>
  <CeboTools/>
 </div>;
}
