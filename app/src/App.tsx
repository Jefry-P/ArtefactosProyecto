import EscudoScreen,{escudoSession} from './features/escudo/EscudoScreen';
import SanitizadorScreen,{sanitizadorSession} from './features/sanitizador/SanitizadorScreen';
import CeboScreen from './features/cebo/CeboScreen';
import {demoMode} from './features/demo/flag';
import {useEffect,useRef,useState,type FormEvent,type ReactNode} from 'react';
import {useStore} from 'zustand';
import {Capacitor} from '@capacitor/core';
import {modeAvailable,type NodeRequest as CommandRequest,type Profile} from './protocol';
import {ModuleSection,moduleLabels,eventSummary} from './ModuleSections';
import {nodeStore} from './store';
import AlertsPanel from './features/notifications/AlertsPanel';
import SystemAlertsControl from './features/notifications/SystemAlertsControl';
import {systemAlerts} from './features/notifications/instance';
import {alertStore,attachAlerts} from './features/notifications/alerts';
import {controller,ble,connectBle,connectMqtt,disconnectAll,loadHistory,recover,send} from './controller';
const profiles:{id:Profile;label:string;detail:string}[]=[{id:'idle',label:'Reposo',detail:'Recursos de red detenidos'},{id:'escudo',label:'Escudo',detail:'Control BLE · sin asociación Wi-Fi'},{id:'sanitizador',label:'Sanitizador',detail:'Auditoría y pasarela autorizadas'},{id:'cebo',label:'Cebo',detail:'STA y MQTT autorizados'}];
function Field({label,children}:{label:string;children:ReactNode}){return <label className="field"><span>{label}</span>{children}</label>;}
export default function App(){
 useEffect(()=>escudoSession.start(),[]);
 useEffect(()=>sanitizadorSession.start(),[]);
 const state=useStore(nodeStore);const [busy,setBusy]=useState(false);
 useEffect(()=>attachAlerts(l=>controller.observeLiveEvents(l),alertStore,alert=>void systemAlerts.deliver(alert)),[]);
 const [historyReset,setHistoryReset]=useState(false);
 useEffect(()=>controller.observeHistoryReset(()=>setHistoryReset(true)),[]);
 useEffect(()=>{const back=()=>{if(document.visibilityState==='visible')void controller.resume();};document.addEventListener('visibilitychange',back);return()=>document.removeEventListener('visibilitychange',back);},[]);
 const [section,setSection]=useState<'overview'|Exclude<Profile,'idle'>>('overview');
 useEffect(()=>{void systemAlerts.refresh();const back=()=>{if(document.visibilityState==='visible')void systemAlerts.refresh();};document.addEventListener('visibilitychange',back);return()=>document.removeEventListener('visibilitychange',back);},[]);
 const navRef=useRef<HTMLElement>(null);const [ceboOpens,setCeboOpens]=useState(0);
 // Opening Cebo from an alert or a notification also brings the start of the module into view,
 // even when Cebo was already selected and the page was scrolled down.
 const openCebo=()=>{setSection('cebo');setCeboOpens(n=>n+1);};
 useEffect(()=>{if(ceboOpens>0)navRef.current?.scrollIntoView({block:'start'});},[ceboOpens]);
 useEffect(()=>systemAlerts.notifier.onTap?.(()=>openCebo()),[]);
 const configRef=useRef<HTMLFormElement>(null);const mqttRef=useRef<HTMLFormElement>(null);
 const snapshot=state.snapshot;const payload=snapshot?.payload;
 const connected=Object.values(state.links).includes('connected');
 const canCommand=state.links.ble==='connected'||(state.links.mqtt==='connected'&&!state.stale);
 async function act(action:()=>Promise<unknown>){setBusy(true);state.setError(null);try{await action();}catch(e){state.setError(e instanceof Error?e.message:'No se pudo completar la operación.');}finally{setBusy(false);}}
 useEffect(()=>{const timer=setInterval(()=>nodeStore.getState().tick(performance.now()),1000);return()=>clearInterval(timer);},[]);
 useEffect(()=>{void loadHistory().catch(()=>nodeStore.getState().setError('Historial local no disponible.'));},[]);
 async function mqttSubmit(e:FormEvent<HTMLFormElement>){
  e.preventDefault();const form=e.currentTarget,data=new FormData(form);
  const settings={endpoint:String(data.get('endpoint')),deviceId:String(data.get('deviceId'))};
  await act(()=>connectMqtt(settings));
 }
 async function configure(e:FormEvent<HTMLFormElement>){
  e.preventDefault();const form=e.currentTarget,data=new FormData(form);
  const request:CommandRequest={operation:'configure_connectivity',args:{ssid:String(data.get('ssid')),wifi_password:String(data.get('wifi_password')),mqtt_uri:String(data.get('mqtt_uri'))}};
  for(const name of ['wifi_password']){(form.elements.namedItem(name) as HTMLInputElement).value='';data.delete(name);}
  try{await act(()=>send(request,'ble'));}finally{request.args.wifi_password='';form.reset();}
 }
 return <div className="app-shell">
  <header className="topbar"><a href="#" className="brand"><span className="brand-mark">S</span><span>Sentinel <b>Node</b><small>Protocolo {state.metadata?.version??snapshot?.version??'v1 / v2'}</small></span></a><span className={'connection-tag '+(connected?'active':'')}><i/>{connected?'Canal conectado':'Sin conexión'}</span></header>
  <main>
   <AlertsPanel onOpenCebo={openCebo}/>
   <SystemAlertsControl/>
   <div className="intro"><div><p className="eyebrow">LABORATORIO / CONTROL LOCAL</p><h1>Estado del nodo</h1><p>Conecta un nodo autorizado para consultar su estado y controlar sus perfiles de recursos.</p></div><button className="subtle" disabled={busy||!connected} onClick={()=>void act(disconnectAll)}>Desconectar sesión</button></div>
   {demoMode&&<div className="notice" role="status"><strong>Modo demostración.</strong> Esta compilación usa un nodo simulado dentro de la app. Ningún dato proviene de un ESP32 real.</div>}
   {state.error&&<div className="error-banner" role="alert"><div><strong>No se completó la operación</strong><p>{state.error}</p></div><button className="subtle" onClick={()=>state.setError(null)} aria-label="Cerrar error">×</button></div>}
   <nav ref={navRef} className="module-nav" aria-label="Secciones de módulos"><button className={section==='overview'?'selected':''} aria-pressed={section==='overview'} onClick={()=>setSection('overview')}>General</button>{(Object.keys(moduleLabels) as Exclude<Profile,'idle'>[]).map(profile=><button key={profile} aria-pressed={section===profile} disabled={snapshot?.version!==2||!modeAvailable(snapshot,profile)} onClick={()=>setSection(profile)}>{moduleLabels[profile]}{snapshot?.version!==2||!modeAvailable(snapshot,profile)?' · No disponible':''}</button>)}</nav>
   {section==='escudo'&&<EscudoScreen/>}
   {section==='sanitizador'&&<SanitizadorScreen/>}
   {section==='cebo'&&<CeboScreen/>}
   {section!=='escudo'&&<>
   <div className="dashboard-grid">
    <section className="card status-card"><div className="section-top"><div><p className="eyebrow">TELEMETRÍA DEL DISPOSITIVO</p><h2>{state.deviceId??'Ningún nodo seleccionado'}</h2></div><span className={'badge '+(state.stale?'warning':'good')}>{snapshot?(state.stale?'Estado antiguo':'Actualizado en vivo'):'Sin estado'}</span></div>
     {snapshot&&payload?<><div className="profile-display"><span className="profile-icon">◈</span><div><h3>{profiles.find(p=>p.id===payload.profile)?.label}</h3><p>Fase: <b>{payload.phase}</b> · revisión <b>{payload.revision}</b></p></div></div>
      <dl className="facts"><div><dt>Arranque</dt><dd>{snapshot.boot_id}</dd></div><div><dt>Uptime del nodo</dt><dd>{(snapshot.uptime_ms/1000).toFixed(1)} s</dd></div><div><dt>Hora / calidad</dt><dd>{snapshot.timestamp?new Date(snapshot.timestamp).toLocaleString():'Sin referencia UTC'} · {snapshot.time_quality}</dd></div><div><dt>Última orden aplicada</dt><dd>{payload.last_command_id??'Sin orden aplicada'}</dd></div></dl>
      <div className="link-grid">{Object.entries(payload.transport).map(([name,value])=><div key={name}><span>{name.toUpperCase()} en nodo</span><strong>{value}</strong></div>)}</div>
      <p className="muted">OLED {payload.peripherals.oled?'disponible':'no disponible'} · botón {payload.peripherals.button?'disponible':'no disponible'}</p>
      {payload.error&&<p className="inline-error">Diagnóstico del nodo: {payload.error}</p>}
     </>:<div className="empty"><span>◎</span><h3>Esperando un dispositivo</h3><p>La vista se completa con mensajes validados del ESP32. Un estado MQTT retenido se mostrará como antiguo hasta recibir una actualización en vivo.</p></div>}
     <div className="card-actions"><button disabled={!canCommand||busy} onClick={()=>void act(()=>send({operation:'get_state',args:{}}))}>Consultar estado</button><button className="subtle" disabled={busy||state.links.ble!=='connected'} onClick={()=>void act(()=>send({operation:'set_time',args:{timestamp:new Date().toISOString()}},'ble'))}>Sincronizar hora por BLE</button></div>
    </section>
    <section className="card"><p className="eyebrow">CAMBIO CONFIRMADO POR EL NODO</p><h2>Perfiles de recursos</h2><p className="muted">Solo un perfil activo. La conectividad y las capacidades del módulo se informan por separado.</p><div className="profile-options">{profiles.map(profile=><button key={profile.id} className={'profile-option '+(payload?.profile===profile.id?'selected':'')} disabled={busy||!canCommand||!modeAvailable(snapshot,profile.id)} onClick={()=>void act(()=>send({operation:'set_mode',args:{mode:profile.id}}))}><span><b>{profile.label}</b><small>{modeAvailable(snapshot,profile.id)?profile.detail:'No disponible en este nodo'}</small></span><span aria-hidden="true">{payload?.profile===profile.id?'●':'→'}</span></button>)}</div><p className="notice">Publicar o recibir una orden no confirma su aplicación. Si se corta el canal, el resultado permanece pendiente hasta recibir ack aplicado o reconciliar estado/revisión.</p>
     <h3 className="minor-title">Capacidades reportadas</h3>{payload?<div className="capabilities">{Object.entries(payload.capabilities).map(([name,enabled])=><span className={enabled?'enabled':''} key={name}>{enabled?'✓':'○'} {name}</span>)}</div>:<p className="muted">Conecta para leer capacidades reales.</p>}
    </section>
   </div>
   <div className="dashboard-grid connection-grid">
    <section className="card"><div className="section-top"><div><p className="eyebrow">CONTROL CERCA DEL NODO</p><h2>Bluetooth protegido</h2></div><span className="badge">{state.links.ble}</span></div><ol className="steps"><li>Mantén el botón físico 3 s para abrir la ventana de 120 s.</li><li>Selecciona el nodo e introduce en Android el código de la OLED o del monitor serie si habilitaste la salida de pruebas.</li><li>La app crea el bond y lee metadatos protegidos. El firmware exige LE Secure Connections y MITM.</li></ol><p className="muted">{Capacitor.getPlatform()==='android'?'Permite Dispositivos cercanos cuando Android lo solicite.':'BLE requiere la aplicación Android. En este navegador puedes conectar por WS.'}</p><div className="card-actions"><button disabled={busy} onClick={()=>void act(connectBle)}>Buscar y conectar BLE</button><button className="subtle" disabled={busy||state.links.ble!=='connected'} onClick={()=>void act(()=>ble.disconnect())}>Desconectar BLE</button></div></section>
    <section className="card"><div className="section-top"><div><p className="eyebrow">BROKER DE LABORATORIO</p><h2>MQTT sobre WS</h2></div><span className="badge">{state.links.mqtt}</span></div><form ref={mqttRef} onSubmit={e=>void mqttSubmit(e)} autoComplete="off"><Field label="Endpoint WS"><input required name="endpoint" type="url" defaultValue="ws://192.168.1.10:9001/mqtt" placeholder="ws://192.168.1.10:9001/mqtt"/></Field><div className="form-grid"><Field label="ID de nodo"><input required name="deviceId" pattern="[A-Za-z0-9._:\-]{1,64}" placeholder="ID mostrado por el nodo"/></Field></div><p className="muted">Usa la IP del PC en la misma red de confianza. La conexión no está cifrada. Acceso anónimo: no hay cuentas ni roles; cualquier cliente con acceso al broker puede leer y publicar.</p><div className="card-actions"><button disabled={busy} type="submit">Conectar WS</button><button type="button" className="subtle" disabled={busy||state.links.mqtt!=='connected'} onClick={()=>void act(()=>controller.disconnectMqtt())}>Desconectar WS</button></div></form></section>
   </div>
   <section className="card config-card"><p className="eyebrow">APROVISIONAMIENTO SOLO POR BLE</p><h2>Conectividad del dispositivo</h2><p className="muted">El nodo conserva la configuración durante reinicios normales. Tras reinstalar por USB puede requerir configurarla otra vez. Configurar no activa STA/MQTT hasta seleccionar Cebo.</p><form ref={configRef} onSubmit={e=>void configure(e)} autoComplete="off"><fieldset disabled={busy||state.links.ble!=='connected'}><div className="form-grid"><Field label="SSID de red autorizada"><input required name="ssid" maxLength={32}/></Field><Field label="Contraseña Wi-Fi"><input name="wifi_password" type="password" maxLength={63} autoComplete="new-password"/></Field><Field label="URI MQTT del nodo"><input required name="mqtt_uri" type="url" defaultValue="mqtt://192.168.1.10:1883" maxLength={256}/></Field></div><p className="muted">Usa la misma IP del PC que en la conexión de la app, con puerto 1883. No se necesitan certificados.</p><button type="submit">Enviar configuración protegida</button></fieldset></form></section>
   <section className="card"><div className="section-top"><div><p className="eyebrow">RESULTADOS CORRELACIONADOS</p><h2>Órdenes de esta sesión</h2></div><span className="muted">Últimas 32 · sin argumentos privados</span></div>{state.commands.length?<div className="table-scroll"><table><thead><tr><th>Operación / ID</th><th>Revisión esperada</th><th>Resultado</th><th>Diagnóstico</th></tr></thead><tbody>{[...state.commands].reverse().map(command=><tr key={command.id}><td>{command.operation}<small>{command.id}</small></td><td>{command.expectedRevision}</td><td><span className={'badge '+(command.status==='applied'?'good':command.status==='rejected'?'warning':'')}>{command.status}</span></td><td>{command.error??'—'}</td></tr>)}</tbody></table></div>:<p className="muted empty-line">No se han enviado órdenes en esta sesión.</p>}</section>
   <section className="card"><div className="section-top"><div><p className="eyebrow">REGISTRO LOCAL / MÁXIMO 256 POR NODO</p><h2>Historial de eventos</h2></div><button className="subtle" disabled={busy||!canCommand} onClick={()=>void act(()=>recover())}>Recuperar por cursor</button></div><p className="muted">Cursor de página confirmado: {state.cursor}. Los eventos repetidos se deduplican; recibir datos en vivo no adelanta este cursor.</p>{historyReset&&<p className="notice" role="status">El historial del nodo se reinició (por ejemplo, tras reinstalar por USB). El historial anterior quedó archivado en este teléfono y no se mezcla con los eventos actuales.</p>}{state.gap&&<p className="notice" role="status">Discontinuidad reportada: el nodo conserva el rango {state.gap.retained_from}–{state.gap.retained_to}. Hay registros sobrescritos o huecos del registro del dispositivo.</p>}{state.events.length?<div className="table-scroll"><table><thead><tr><th>Cursor / evento</th><th>Perfil</th><th>Hora / calidad</th><th>Diagnóstico</th></tr></thead><tbody>{state.events.map(event=><tr key={event.message_id}><td>#{event.payload.journal_seq} {event.payload.name}<small>{event.message_id}</small></td><td>{event.payload.profile}<small>{event.version===2?(event.payload.origin==='simulated'?'Simulado':'Real'):'Origen no informado (v1)'}</small></td><td>{event.timestamp?new Date(event.timestamp).toLocaleString():`Uptime ${(event.uptime_ms/1000).toFixed(1)} s`}<small>{event.time_quality} · {event.boot_id}</small></td><td>{eventSummary(event)}</td></tr>)}</tbody></table></div>:<p className="muted empty-line">No hay eventos recibidos para este nodo.</p>}</section>
   </>}
   <footer>Sentinel Node · Base compartida <span>Los perfiles preparados no certifican seguridad ni completan los módulos del MVP.</span></footer>
  </main>
 </div>;
}
