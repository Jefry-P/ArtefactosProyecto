import ConfigurationForms from './ConfigurationForms';
import {useState,type FormEvent,type ReactNode} from 'react';
import {useStore} from 'zustand';
import type {V2AuditCheck,V2AuditEvidence,V2LinkState,V2ServiceState} from '@sentinel/contracts';
import {nodeStore} from '../../store';
import {controller} from '../../controller';
import {runCommand,useAction} from '../../actions';
import {PaginatedTable} from '../../Pagination';
import type {NodeRequest} from '../../protocol';
import {demoMode} from '../demo/flag';
import {currentAudit,blockedDomains,createSanitizadorSession,formatBytes} from './model';
import './sanitizador.css';

type Action = NodeRequest['operation'] | 'clients-more' | 'rules-more' | `remove:${string}`;

export const sanitizadorSession=createSanitizadorSession(controller);
const linkLabels:Record<V2LinkState,string>={disconnected:'Desconectada',connecting:'Conectando',connected:'Conectada',error:'Error'};
const auditLabels={idle:'Sin auditoría',running:'En ejecución',complete:'Completada',error:'Error'};
const gatewayLabels={stopped:'Detenida',starting:'Iniciando',running:'En ejecución',degraded:'Degradada',error:'Error'};
const serviceLabels={stopped:'Detenido',starting:'Iniciando',running:'En ejecución',error:'Error'};
const checkLabels:Record<V2AuditCheck['status'],string>={ok:'Correcta',warning:'Advertencia',failed:'Fallida',inconclusive:'No concluyente'};
const connectivityLabels={online:'En línea',limited:'Limitada',offline:'Sin conexión',unknown:'Desconocida'};
const rssiReasons={not_available:'No disponible',not_associated:'No asociado',driver_unsupported:'No compatible con el controlador'};
const evidenceLabels:Record<V2AuditEvidence[number],string>={dns_answer:'Respuesta DNS recibida',dns_timeout:'DNS sin respuesta a tiempo',dns_mismatch:'Respuesta DNS distinta a la esperada',https_valid:'Certificado HTTPS válido',tls_invalid:'Certificado HTTPS no válido',https_timeout:'HTTPS sin respuesta a tiempo',portal_redirect:'Redirección típica de portal cautivo',portal_content_mismatch:'Contenido distinto al esperado',portal_clear:"Sin indicios de portal cautivo en esta prueba",portal_unreachable:'Portal no alcanzable',no_upstream:'Sin red externa',not_run:'No se ejecutó'};
const service=(s:V2ServiceState)=>s.available?serviceLabels[s.status]:'No disponible';
function Field({label,children}:{label:string;children:ReactNode}){return <label className="field"><span>{label}</span>{children}</label>;}
function Origin({origin}:{origin:'real'|'simulated'|null}){
 if(origin===null)return <span className="badge">Consulta directa al nodo</span>;
 return <span className={'badge '+(origin==='simulated'?'warning':'good')}>{origin==='simulated'?'Simulado':'Real'}</span>;
}
export default function SanitizadorScreen(){
 const state=useStore(nodeStore),view=useStore(sanitizadorSession.view);
 const [upstreamFeedback,setUpstreamFeedback]=useState('');
 const {busy,run:runAction}=useAction(error=>{state.setError(error);if(error)setUpstreamFeedback('');});
 const p=state.snapshot?.version===2?state.snapshot.payload:null,mod=p?.profile==='sanitizador'?p.module:null;
 const live=state.links.ble==='connected'&&!state.stale&&state.snapshot?.boot_id===state.metadata?.boot_id;
 const ready=live&&p?.phase==='ready'&&mod!==null;
 const metrics=state.metrics.sanitizador,values=metrics&&metrics.version===2&&metrics.payload.scope==='sanitizador'?metrics.payload.values:null;
 const selectedAudit=currentAudit(state.snapshot,view,state.events,live&&busy!=='sanitizador.audit');
 const audit=selectedAudit?.audit??null,auditOrigin=selectedAudit?.origin??null;
 const lastAuditCommand=[...state.commands].reverse().find(c=>c.operation==='sanitizador.audit'&&c.boot===state.snapshot?.boot_id);
 const auditCommandLabels={sending:'Enviando',pending:'Pendiente',accepted:'Aceptada; esperando resultado',applied:'Aplicada',rejected:'Rechazada',interrupted:'Interrumpida'};
 const blocked=blockedDomains(state.events);
 const actionBusy=(action:Action)=>busy===action;
 const configuring=actionBusy('sanitizador.configure_upstream')||(live&&mod?.upstream==='connecting');
 const auditing=actionBusy('sanitizador.audit')||(live&&mod?.audit_status==='running');
 const starting=actionBusy('sanitizador.gateway_start')||(live&&mod?.gateway_status==='starting');
 function run(request:NodeRequest,action:Action=request.operation){
  return runAction(action,signal=>runCommand(request,{channel:'ble',signal}));
 }
 async function configureUpstream(e:FormEvent<HTMLFormElement>){
  e.preventDefault();const form=e.currentTarget,data=new FormData(form);
  const request={operation:'sanitizador.configure_upstream',args:{ssid:String(data.get('ssid')??''),wifi_password:String(data.get('wifi_password')??'')}} satisfies NodeRequest;
  (form.elements.namedItem('wifi_password') as HTMLInputElement).value='';data.delete('wifi_password');
  const clearPassword=()=>{request.args.wifi_password='';};
  setUpstreamFeedback('');
  try{
   await runAction(request.operation,async signal=>{
    await runCommand(request,{channel:'ble',signal,onSent:clearPassword});
    if(!signal.aborted)setUpstreamFeedback('El nodo confirmó la configuración de red externa. Comprueba que su estado pase a Conectada antes de iniciar la pasarela.');
   });
  }finally{clearPassword();form.reset();}
 }
 async function startAudit(e:FormEvent<HTMLFormElement>){
  e.preventDefault();const data=new FormData(e.currentTarget);
  await run({operation:'sanitizador.audit',args:{dns_name:String(data.get('dns_name')??'').trim().toLowerCase(),https_url:String(data.get('https_url')??'').trim(),portal_url:String(data.get('portal_url')??'').trim()}});
 }
 async function putRule(e:FormEvent<HTMLFormElement>){
  e.preventDefault();const form=e.currentTarget,data=new FormData(form);
  const domain=String(data.get('domain')??'').trim().toLowerCase().replace(/\.$/,'');
  const action=data.get('action')==='allow'?'allow':'block';
  await runAction('sanitizador.rules.put',async signal=>{
   await runCommand({operation:'sanitizador.rules.put',args:{rule_id:'rule-'+crypto.randomUUID().slice(0,8),domain,action,include_subdomains:data.get('include_subdomains')==='on'}},{channel:'ble',signal});
   if(!signal.aborted)form.reset();
  });
 }
 const banner=demoMode&&<div className="notice" role="status"><strong>Modo demostración.</strong> Todo lo que ves aquí lo genera un nodo simulado dentro de la app. No viene del ESP32 ni de una red real.</div>;
 if(!mod)return <section className="card san-screen" aria-label="Auditor y Sanitizador">{banner}<h2>Auditor y Sanitizador</h2><p className="muted">{state.snapshot?'Modo detenido. Selecciona el perfil Sanitizador en la pestaña General; el contenido aparece cuando el nodo confirma el cambio.':'Conecta un nodo por BLE para ver esta sección.'}</p></section>;
 const idle=ready&&!busy;
 return <div className="san-screen" aria-label="Auditor y Sanitizador">
  {banner}
  <section className="card"><div className="section-top"><div><p className="eyebrow">ESTADO REPORTADO POR EL NODO</p><h2>Auditor y Sanitizador</h2></div><span className={'badge '+(live?'good':'warning')}>{live?'Actualizado en vivo':'Estado antiguo o sin enlace BLE'}</span></div>
   <dl className="facts"><div><dt>Red externa</dt><dd>{linkLabels[mod.upstream]}</dd></div><div><dt>Auditoría</dt><dd>{auditLabels[mod.audit_status]}</dd></div><div><dt>Pasarela</dt><dd>{gatewayLabels[mod.gateway_status]}</dd></div><div><dt>Punto de acceso</dt><dd>{service(mod.ap)}</dd></div><div><dt>DHCP / NAT</dt><dd>{service(mod.dhcp)} / {service(mod.nat)}</dd></div><div><dt>DNS / DoH</dt><dd>{service(mod.dns)} / {service(mod.doh)}</dd></div><div><dt>Clientes / reglas</dt><dd>{mod.client_count} / {mod.rule_count}</dd></div></dl>
   {mod.audit_status==='error'&&<p className="inline-error" role="alert">El nodo reporta error de auditoría. No hay una auditoría vigente confirmada. Revisa la orden y sus resultados antes de iniciar la pasarela.</p>}
   {mod.gateway_status==='degraded'&&<p className="notice" role="status">La pasarela está degradada. Revisa auditoría y servicios; servicios en ejecución no equivalen a una auditoría vigente.</p>}
   <p className="notice">Esto muestra el estado del módulo, no una garantía de seguridad. La pasarela no es una VPN y no demuestra que la red externa sea confiable.</p>
  </section>
  <div className="dashboard-grid">
   <section className="card"><p className="eyebrow">SOLO POR BLE PROTEGIDO</p><h2>Red externa</h2>
    <form onSubmit={e=>void configureUpstream(e)} autoComplete="off"><fieldset disabled={!idle||mod.gateway_status!=='stopped'}>
     <Field label="Nombre de la red (SSID)"><input required name="ssid" maxLength={32}/></Field>
     <Field label="Contraseña Wi-Fi"><input name="wifi_password" type="password" maxLength={63} autoComplete="new-password"/></Field>
     <button type="submit" aria-busy={configuring} disabled={configuring}>Enviar y conectar</button></fieldset></form>
    {upstreamFeedback&&<p className="notice" role="status">{upstreamFeedback}</p>}
    <p className="muted">La contraseña viaja una sola vez por BLE protegido y no se guarda en el historial ni en la lista de órdenes. Detén la pasarela antes de cambiar de red.{demoMode?' En la demostración, el nombre DEMO-FALLO provoca un error de conexión para probar ese caso.':''}</p>
    <div className="card-actions"><button aria-busy={starting} disabled={!idle||mod.upstream!=='connected'||mod.gateway_status!=='stopped'} onClick={()=>void run({operation:'sanitizador.gateway_start',args:{}})}>Iniciar pasarela</button><button className="subtle" aria-busy={actionBusy('sanitizador.gateway_stop')} disabled={!idle||mod.gateway_status==='stopped'} onClick={()=>void run({operation:'sanitizador.gateway_stop',args:{}})}>Detener pasarela</button></div>
   </section>
   <section className="card"><p className="eyebrow">COMPROBACIONES A LA RED EXTERNA</p><h2>Auditoría</h2>
    <form onSubmit={e=>void startAudit(e)}><fieldset disabled={!idle||mod.audit_status==='running'}>
     <Field label="Nombre DNS a resolver"><input required name="dns_name" defaultValue="example.com"/></Field>
     <Field label="URL HTTPS a verificar"><input required name="https_url" type="url" defaultValue="https://example.com/"/></Field>
     <Field label="URL para detectar portal cautivo"><input required name="portal_url" type="url" defaultValue="http://connectivitycheck.gstatic.com/generate_204"/></Field>
     <button type="submit" aria-busy={auditing}>Ejecutar auditoría</button></fieldset></form>
    <div className="card-actions"><button className="subtle" aria-busy={actionBusy('sanitizador.audit_result')} disabled={!idle||!mod.audit_job_id} onClick={()=>{if(mod.audit_job_id)void run({operation:'sanitizador.audit_result',args:{job_id:mod.audit_job_id}});}}>Consultar resultado</button></div>
    <details><summary>Detalles técnicos de la auditoría</summary>
    <p className="muted">Trabajo reportado por el nodo: {mod.audit_job_id??'Sin trabajo'}.</p>
    {lastAuditCommand&&<p className={lastAuditCommand.status==='rejected'||lastAuditCommand.status==='interrupted'?'inline-error':'muted'} role="status">Última orden de auditoría: {auditCommandLabels[lastAuditCommand.status]} · {lastAuditCommand.id}{lastAuditCommand.error?` · ${lastAuditCommand.error}`:''}</p>}
    </details>
    {mod.audit_status==='running'&&<p className="muted" role="status">Auditoría en curso. El resultado aparece cuando el nodo lo informa.</p>}
    {audit?<div className="san-checks"><div className="section-top"><h3>Resultado {audit.job_id.slice(0,8)}</h3><Origin origin={auditOrigin}/></div>
     {([['DNS',audit.dns],['HTTPS',audit.https],['Portal cautivo',audit.portal]] as const).map(([label,check])=><div key={label} className="san-check"><div><strong>{label}</strong><small>{check.evidence.map(code=>evidenceLabels[code]).join(' · ')}</small></div><div><span className={'badge '+(check.status==='ok'?'good':check.status==='failed'?'warning':'')}>{checkLabels[check.status]}</span><small>{check.response_ms===null?'Sin tiempo medido':`${check.response_ms} ms`}</small></div></div>)}
     <p className="muted">Conectividad global: {connectivityLabels[audit.connectivity]}. Una prueba «no concluyente» no equivale a éxito.</p></div>
     :<p className="muted empty-line">No hay resultado vigente para el trabajo y arranque actuales. Los resultados anteriores permanecen en el historial.</p>}
   </section>
  </div>
  <ConfigurationForms/>
  <section className="card"><div className="section-top"><div><p className="eyebrow">CONTADORES ACUMULADOS DEL ARRANQUE</p><h2>Tráfico y DNS</h2></div></div>
   {values?<div className="san-stats"><div><span>Clientes</span><strong>{values.clients}</strong></div><div><span>Subida IPv4</span><strong>{formatBytes(values.ipv4_upload_bytes)}</strong></div><div><span>Bajada IPv4</span><strong>{formatBytes(values.ipv4_download_bytes)}</strong></div><div><span>Consultas DNS</span><strong>{values.dns_queries}</strong></div><div><span>Dominios bloqueados</span><strong>{values.dns_blocked}</strong></div><div><span>Aciertos de caché</span><strong>{values.dns_cache_hits}</strong></div><div><span>Fallos DNS</span><strong>{values.dns_failures}</strong></div><div><span>Última latencia DNS</span><strong>{values.dns_latency_ms===null?'No disponible':`${values.dns_latency_ms} ms`}</strong></div></div>
    :<p className="muted empty-line">Sin métricas todavía. Aparecen cuando la pasarela está en ejecución.</p>}
   <p className="muted">Los bytes son tráfico IPv4 contado por el nodo (1 KiB = 1024 B). No es el rendimiento de la señal de radio.</p>
  </section>
  <section className="card"><div className="section-top"><div><p className="eyebrow">DISPOSITIVOS EN EL PUNTO DE ACCESO</p><h2>Clientes conectados</h2></div><div className="card-actions san-inline"><button className="subtle" aria-busy={actionBusy('sanitizador.clients')} disabled={!idle} onClick={()=>void run({operation:'sanitizador.clients',args:{after:null,limit:4}})}>Actualizar lista</button>{view.clientsNext!==null&&<button className="subtle" aria-busy={actionBusy('clients-more')} disabled={!idle} onClick={()=>{const after=view.clientsNext;if(after!==null)void run({operation:'sanitizador.clients',args:{after,limit:4}},'clients-more');}}>Cargar más</button>}</div></div>
   {view.clientsLoaded?(view.clients.length?<PaginatedTable key={state.deviceId} label="Clientes conectados" rows={view.clients} pageSize={4}
     headers={['MAC','IP','Señal (RSSI)','Subida','Bajada']}>
    {c=><tr key={c.mac}><td>{c.mac}</td><td>{c.ipv4}</td><td>{c.rssi===null?<>No disponible<small>{c.rssi_reason?rssiReasons[c.rssi_reason]:''}</small></>:`${c.rssi} dBm`}</td><td>{formatBytes(c.ipv4_upload_bytes)}</td><td>{formatBytes(c.ipv4_download_bytes)}</td></tr>}
   </PaginatedTable>:<p className="muted empty-line">No hay clientes conectados.</p>)
    :<p className="muted empty-line">Pulsa «Actualizar lista» para consultar al nodo.</p>}
   <p className="muted">El RSSI es el de cada cliente. El contrato no define la señal de la red externa.</p>
  </section>
  <div className="dashboard-grid">
   <section className="card"><div className="section-top"><div><p className="eyebrow">FILTRADO POR DOMINIO</p><h2>Reglas</h2></div><button className="subtle" aria-busy={actionBusy('sanitizador.rules.list')} disabled={!idle} onClick={()=>void run({operation:'sanitizador.rules.list',args:{after:null,limit:4}})}>Actualizar reglas</button></div>
    <form onSubmit={e=>void putRule(e)}><fieldset disabled={!idle}><div className="form-grid"><Field label="Dominio"><input required name="domain" placeholder="tracker.example"/></Field><Field label="Acción"><select name="action" defaultValue="block"><option value="block">Bloquear</option><option value="allow">Permitir</option></select></Field></div>
     <label className="san-check-row"><input type="checkbox" name="include_subdomains" defaultChecked/> Incluir subdominios</label><button type="submit" aria-busy={actionBusy('sanitizador.rules.put')}>Guardar regla</button></fieldset></form>
    {demoMode&&<p className="muted">Demostración: el nodo simulado consulta dominios de prueba (por ejemplo tracker.example) y también cualquier dominio que guardes aquí. El bloqueo se ve cuando la pasarela está en ejecución.</p>}
    {view.rules.length?<PaginatedTable key={state.deviceId} label="Reglas" rows={view.rules} pageSize={4}
      headers={['Dominio','Acción','Acciones']}>
     {r=><tr key={r.rule_id}><td>{r.domain}<small>{r.include_subdomains?'con subdominios':'solo este dominio'}</small></td><td>{r.action==='block'?'Bloquear':'Permitir'}</td><td><button className="subtle" aria-busy={actionBusy(`remove:${r.rule_id}`)} disabled={!idle} onClick={()=>void run({operation:'sanitizador.rules.remove',args:{rule_id:r.rule_id}},`remove:${r.rule_id}`)}>Quitar</button></td></tr>}
    </PaginatedTable>
     :<p className="muted empty-line">{view.rulesLoaded?'No hay reglas.':'Sin reglas cargadas. Pulsa «Actualizar reglas» para consultar al nodo.'}</p>}
    {view.rulesNext!==null&&<div className="card-actions"><button className="subtle" aria-busy={actionBusy('rules-more')} disabled={!idle} onClick={()=>{const after=view.rulesNext;if(after!==null)void run({operation:'sanitizador.rules.list',args:{after,limit:4}},'rules-more');}}>Cargar más reglas</button></div>}
   </section>
   <section className="card"><p className="eyebrow">EVENTOS DNS RECIBIDOS</p><h2>Dominios bloqueados recientes</h2>
    {blocked.length?<PaginatedTable key={state.deviceId} label="Dominios bloqueados recientes" rows={blocked}
      headers={['Dominio','Cliente','Origen']}>
     {b=><tr key={b.id}><td>{b.domain}<small>uptime {(b.uptimeMs/1000).toFixed(0)} s</small></td><td>{b.client}</td><td><Origin origin={b.origin}/></td></tr>}
    </PaginatedTable>
     :<p className="muted empty-line">Sin bloqueos registrados.</p>}
    <p className="muted">Un bloqueo significa que una regla coincidió con la consulta. No indica por sí solo una amenaza.</p>
   </section>
  </div>
 </div>;
}
