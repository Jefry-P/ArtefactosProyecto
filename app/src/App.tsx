import PushControl from './features/notifications/PushControl';
import EscudoScreen,{escudoSession} from './features/escudo/EscudoScreen';
import SanitizadorScreen,{sanitizadorSession} from './features/sanitizador/SanitizadorScreen';
import CeboScreen from './features/cebo/CeboScreen';
import {demoMode} from './features/demo/flag';
import {useEffect,useRef,useState} from 'react';
import {useStore} from 'zustand';
import {Capacitor} from '@capacitor/core';
import {connectivityConfigured,modeAvailable,operationAvailable,type Profile} from './protocol';
import {moduleLabels,eventSummary} from './ModuleSections';
import {nodeStore} from './store';
import {PaginatedTable} from './Pagination';
import {ble,connectBle,controller,disconnectAll,loadHistory} from './controller';
import {liveSnapshot,runCommand,useAction} from './actions';
import ProvisioningDialog from './features/cebo/ProvisioningDialog';
import AlertsPanel from './features/notifications/AlertsPanel';
import SystemAlertsControl from './features/notifications/SystemAlertsControl';
import {systemAlerts} from './features/notifications/instance';
import {alertStore,attachAlerts} from './features/notifications/alerts';
type Provisioning = {
 activate:boolean;
 manual:boolean;
 opener:HTMLElement|null;
 deviceId:string|null;
 bootId:string|undefined;
 bleConnected:boolean;
};
const profiles:{id:Profile;label:string;detail:string}[]=[{id:'idle',label:'Reposo',detail:'Recursos de red detenidos'},{id:'escudo',label:'Escudo',detail:'Control BLE · sin asociación Wi-Fi'},{id:'sanitizador',label:'Sanitizador',detail:'Auditoría y pasarela autorizadas'},{id:'cebo',label:'Cebo',detail:'STA y MQTT autorizados'}];
function provisioning(activate:boolean,opener:HTMLElement|null,manual=false):Provisioning {
 const {deviceId,metadata,links}=nodeStore.getState();
 return {activate,manual,opener,deviceId,bootId:metadata?.boot_id,bleConnected:links.ble==='connected'};
}
export default function App(){
 useEffect(()=>escudoSession.start(),[]);
 useEffect(()=>sanitizadorSession.start(),[]);
 const state=useStore(nodeStore);
 const {busy,run}=useAction(state.setError);
 const [section,setSection]=useState<'overview'|Exclude<Profile,'idle'>>('overview');
 const [dialog,setDialog]=useState<Provisioning|null>(null);
 const generalTab=useRef<HTMLButtonElement>(null);
 const ceboTab=useRef<HTMLButtonElement>(null);
 const lastButtonMessage=useRef<string|null>(null);
 useEffect(()=>attachAlerts(l=>controller.observeLiveEvents(l),alertStore,alert=>void systemAlerts.deliver(alert)),[]);
 const [historyReset,setHistoryReset]=useState(false);
 useEffect(()=>controller.observeHistoryReset(()=>setHistoryReset(true)),[]);
 useEffect(()=>{const back=()=>{if(document.visibilityState==='visible')void controller.resume();};document.addEventListener('visibilitychange',back);return()=>document.removeEventListener('visibilitychange',back);},[]);
 useEffect(()=>{void systemAlerts.refresh();const back=()=>{if(document.visibilityState==='visible')void systemAlerts.refresh();};document.addEventListener('visibilitychange',back);return()=>document.removeEventListener('visibilitychange',back);},[]);
 const navRef=useRef<HTMLElement>(null);const [ceboOpens,setCeboOpens]=useState(0);
 // Opening Cebo from an alert or a notification also brings the start of the module into view,
 // even when Cebo was already selected and the page was scrolled down.
 const openCebo=()=>{setSection('cebo');setCeboOpens(n=>n+1);};
 useEffect(()=>{if(ceboOpens>0)navRef.current?.scrollIntoView({block:'start'});},[ceboOpens]);
 useEffect(()=>systemAlerts.notifier.onTap?.(()=>openCebo()),[]);
 const snapshot=state.snapshot;
 const payload=snapshot?.payload;
 const live=liveSnapshot(state);
 const configured=connectivityConfigured(live);
 const connected=Object.values(state.links).includes('connected');
 const canCommand=state.links.ble==='connected'||(state.links.mqtt==='connected'&&!state.stale);
 const dialogCurrent=dialog&&dialog.deviceId===state.deviceId&&dialog.bootId===state.metadata?.boot_id&&
  (!dialog.bleConnected||state.links.ble==='connected');
 useEffect(()=>nodeStore.subscribe((next,previous)=>{
  if(next.deviceId!==previous.deviceId||next.metadata?.boot_id!==previous.metadata?.boot_id||
     previous.links.ble==='connected'&&next.links.ble!=='connected')setDialog(null);
 }),[]);
 useEffect(()=>controller.observeMessages((message,channel)=>{
  if(channel!=='ble'||message.version!==2||message.type!=='state'||!message.payload.cebo_button)return;
  const current=nodeStore.getState();
  if(current.links.ble!=='connected'||liveSnapshot(current)!==message||
     !modeAvailable(message,'cebo')||lastButtonMessage.current===message.message_id)return;
  lastButtonMessage.current=message.message_id;
  const opener=document.activeElement instanceof HTMLElement?document.activeElement:null;
  setDialog(existing=>existing??provisioning(true,opener));
 }),[]);
 useEffect(()=>{const timer=setInterval(()=>nodeStore.getState().tick(performance.now()),1000);return()=>clearInterval(timer);},[]);
 useEffect(()=>{void loadHistory().catch(()=>nodeStore.getState().setError('Historial local no disponible.'));},[]);
 function openProvisioning(activate:boolean,opener:HTMLElement,manual=false){setDialog(provisioning(activate,opener,manual));}
 return <div className="app-shell">
  <header className="topbar"><a href="#" className="brand"><img className="brand-mark" src={`${import.meta.env.BASE_URL}sentinel-node-mark.png`} alt="" width={37} height={42}/><span>Sentinel <b>Node</b><small>Protocolo {state.metadata?.version??snapshot?.version??'v1 / v2'}</small></span></a><span className={'connection-tag '+(connected?'active':'')}><i/>{connected?'Canal conectado':'Sin conexión'}</span></header>
  <main>
   <AlertsPanel onOpenCebo={openCebo}/>
   <SystemAlertsControl/>
   <PushControl onOpenCebo={openCebo}/>
   <div className="intro"><div><p className="eyebrow">LABORATORIO / CONTROL LOCAL</p><h1>Estado del nodo</h1><p>Conecta un nodo autorizado para consultar su estado y controlar sus perfiles de recursos.</p></div><button className="subtle" disabled={!connected||!!busy} aria-busy={busy==='disconnect'} onClick={()=>void run('disconnect',disconnectAll)}>Desconectar sesión</button></div>
   {demoMode&&<div className="notice" role="status"><strong>Modo demostración.</strong> Esta compilación usa un nodo simulado dentro de la app. Ningún dato proviene de un ESP32 real.</div>}
   {state.error&&<div className="error-banner" role="alert"><div><strong>No se completó la operación</strong><p>{state.error}</p></div><button className="subtle" onClick={()=>state.setError(null)} aria-label="Cerrar error">×</button></div>}
   {state.links.ble==='connected'&&state.bleNotification&&<div className="notice" role="status">
    {state.bleNotification==='invalid'?'Se descartó una notificación Bluetooth inválida.':'Una notificación Bluetooth quedó incompleta.'} La sesión Bluetooth sigue conectada.
   </div>}
   <nav ref={navRef} className="module-nav" aria-label="Secciones de módulos"><button ref={generalTab} className={section==='overview'?'selected':''} aria-pressed={section==='overview'} onClick={()=>setSection('overview')}>General</button>{(Object.keys(moduleLabels) as Exclude<Profile,'idle'>[]).map(profile=><button key={profile} aria-pressed={section===profile} ref={profile==='cebo'?ceboTab:undefined} disabled={snapshot?.version!==2||!modeAvailable(snapshot,profile)} onClick={event=>{setSection(profile);if(profile==='cebo')openProvisioning(true,event.currentTarget);}}>{moduleLabels[profile]}{snapshot?.version!==2||!modeAvailable(snapshot,profile)?' · No disponible':''}</button>)}</nav>

   {section==='escudo'&&<EscudoScreen/>}
   {section==='sanitizador'&&<SanitizadorScreen/>}
   {section==='cebo'&&<CeboScreen onProvision={(opener,manual)=>openProvisioning(true,opener,manual)}/>}
   {section!=='escudo'&&section!=='cebo'&&<>
   <div className="dashboard-grid">
    <section className="card status-card"><div className="section-top"><div><p className="eyebrow">TELEMETRÍA DEL DISPOSITIVO</p><h2>{state.deviceId??'Ningún nodo seleccionado'}</h2></div><span className={'badge '+(state.stale?'warning':'good')}>{snapshot?(state.stale?'Estado antiguo':'Actualizado en vivo'):'Sin estado'}</span></div>
     {snapshot&&payload?<><div className="profile-display"><span className="profile-icon">◈</span><div><h3>{profiles.find(p=>p.id===payload.profile)?.label}</h3><p>Fase: <b>{payload.phase}</b> · revisión <b>{payload.revision}</b></p></div></div>
      <dl className="facts"><div><dt>Arranque</dt><dd>{snapshot.boot_id}</dd></div><div><dt>Uptime del nodo</dt><dd>{(snapshot.uptime_ms/1000).toFixed(1)} s</dd></div><div><dt>Hora / calidad</dt><dd>{snapshot.timestamp?new Date(snapshot.timestamp).toLocaleString():'Sin referencia UTC'} · {snapshot.time_quality}</dd></div><div><dt>Última orden aplicada</dt><dd>{payload.last_command_id??'Sin orden aplicada'}</dd></div></dl>
      <div className="link-grid">{Object.entries(payload.transport).map(([name,value])=><div key={name}><span>{name.toUpperCase()} en nodo</span><strong>{value}</strong></div>)}</div>
      <p className="muted">OLED {payload.peripherals.oled?'disponible':'no disponible'} · botón {payload.peripherals.button?'disponible':'no disponible'}</p>
      {payload.error&&<p className="inline-error">Diagnóstico del nodo: {payload.error}</p>}
     </>:<div className="empty"><span>◎</span><h3>Esperando un dispositivo</h3><p>La vista se completa con mensajes validados del ESP32. Un estado MQTT retenido se mostrará como antiguo hasta recibir una actualización en vivo.</p></div>}
     <div className="card-actions"><button disabled={!canCommand||!!busy} aria-busy={busy==='state'} onClick={()=>void run('state',signal=>runCommand({operation:'get_state',args:{}},{signal}))}>Consultar estado</button><button className="subtle" disabled={!!busy||state.links.ble!=='connected'} aria-busy={busy==='time'} onClick={()=>void run('time',signal=>runCommand({operation:'set_time',args:{timestamp:new Date().toISOString()}},{channel:'ble',signal}))}>Sincronizar hora por BLE</button></div>
    </section>
    <section className="card"><p className="eyebrow">CAMBIO CONFIRMADO POR EL NODO</p><h2>Perfiles de recursos</h2><p className="muted">Solo un perfil activo. La conectividad y las capacidades del módulo se informan por separado.</p>
     <div className="profile-options">{profiles.map(profile=>{
      const request={operation:'set_mode',args:{mode:profile.id}} as const;
      const detail=!modeAvailable(snapshot,profile.id)?'No disponible en este nodo':
       profile.id!=='cebo'||configured===true?profile.detail:
       configured===false?'Configura la conectividad por BLE':'Aprovisionamiento sin confirmar';
      return <button key={profile.id} className={'profile-option '+(payload?.profile===profile.id?'selected':'')} disabled={!!busy||!canCommand||!(profile.id==='cebo'?modeAvailable(live,'cebo'):operationAvailable(snapshot,request))} aria-busy={busy===profile.id} onClick={event=>{
       if(profile.id==='cebo')openProvisioning(true,event.currentTarget);
       else void run(profile.id,async signal=>{
        await runCommand(request,{signal});
        await runCommand({operation:'get_state',args:{}},{signal,confirms:next=>liveSnapshot(next)?.payload.profile===profile.id});
       });
      }}>
       <span><b>{profile.label}</b><small>{detail}</small></span><span aria-hidden="true">{payload?.profile===profile.id?'●':'→'}</span>
      </button>;
     })}</div>
     <p className="notice">Publicar o recibir una orden no confirma su aplicación. Si se corta el canal, el resultado permanece pendiente hasta recibir ack aplicado o reconciliar estado/revisión.</p>
     <h3 className="minor-title">Capacidades reportadas</h3>{payload?<div className="capabilities">{Object.entries(payload.capabilities).map(([name,enabled])=><span className={enabled?'enabled':''} key={name}>{enabled?'✓':'○'} {name}</span>)}</div>:<p className="muted">Conecta para leer capacidades reales.</p>}
    </section>
   </div>
   <div className="dashboard-grid connection-grid">
    <section className="card"><div className="section-top"><div><p className="eyebrow">CONTROL CERCA DEL NODO</p><h2>Bluetooth protegido</h2></div><span className="badge">{state.links.ble}</span></div><ol className="steps"><li>Mantén el botón físico 3 s para abrir la ventana de 120 s.</li><li>Selecciona el nodo e introduce en Android el código de la OLED o del monitor serie si habilitaste la salida de pruebas.</li><li>La app crea el bond y lee metadatos protegidos. El firmware exige LE Secure Connections y MITM.</li></ol><p className="muted">{Capacitor.getPlatform()==='android'?'Permite Dispositivos cercanos cuando Android lo solicite.':'BLE requiere la aplicación Android.'}</p><div className="card-actions"><button disabled={!!busy||state.links.ble==='connected'} aria-busy={busy==='connect'} onClick={()=>void run('connect',async()=>{await connectBle();})}>Buscar y conectar BLE</button><button className="subtle" disabled={!!busy||state.links.ble!=='connected'} aria-busy={busy==='disconnect-ble'} onClick={()=>void run('disconnect-ble',()=>ble.disconnect())}>Desconectar BLE</button></div></section>
    <section className="card config-card"><h2>Conectividad del nodo</h2>
     <p>Configuración Wi-Fi y MQTT {configured===true?'guardada en el nodo':configured===false?'pendiente de guardar':'sin confirmar'}.</p>
     <div className="card-actions"><button disabled={!!busy||state.links.ble!=='connected'} onClick={event=>openProvisioning(false,event.currentTarget)}>Configurar conectividad</button></div>
    </section>
   </div>
   <section className="card"><div className="section-top"><div><p className="eyebrow">RESULTADOS CORRELACIONADOS</p><h2>Órdenes de esta sesión</h2></div><span className="muted">Últimas 32 · sin argumentos privados</span></div>
    {state.commands.length?<PaginatedTable key={state.deviceId} label="Órdenes de esta sesión" rows={[...state.commands].reverse()}
      headers={['Operación / ID','Revisión esperada','Resultado','Diagnóstico']}>
     {command=><tr key={command.id}><td>{command.operation}<small>{command.id}</small></td><td>{command.expectedRevision}</td><td><span className={'badge '+(command.status==='applied'?'good':command.status==='rejected'?'warning':'')}>{command.status}</span></td><td>{command.error??'—'}</td></tr>}
    </PaginatedTable>:<p className="muted empty-line">No se han enviado órdenes en esta sesión.</p>}
   </section>
   <section className="card"><div className="section-top"><div><p className="eyebrow">REGISTRO LOCAL / MÁXIMO 256 POR NODO</p><h2>Historial de eventos</h2></div><button className="subtle" disabled={!!busy||!canCommand} aria-busy={busy==='history'} onClick={()=>void run('history',signal=>runCommand({operation:'read_events',args:{after_cursor:nodeStore.getState().cursor,limit:8}},{signal}))}>Recuperar por cursor</button></div><p className="muted">Cursor de página confirmado: {state.cursor}. Los eventos repetidos se deduplican; recibir datos en vivo no adelanta este cursor.</p>{historyReset&&<p className="notice" role="status">El historial del nodo se reinició (por ejemplo, tras reinstalar por USB). El historial anterior quedó archivado en este teléfono y no se mezcla con los eventos actuales.</p>}{state.gap&&<p className="notice" role="status">Discontinuidad reportada: el nodo conserva el rango {state.gap.retained_from}–{state.gap.retained_to}. Hay registros sobrescritos o huecos del registro del dispositivo.</p>}
    {state.events.length?<PaginatedTable key={state.deviceId} label="Historial de eventos" rows={state.events}
      headers={['Cursor / evento','Perfil','Hora / calidad','Diagnóstico']}>
     {event=><tr key={event.message_id}><td>#{event.payload.journal_seq} {event.payload.name}<small>{event.message_id}</small></td><td>{event.payload.profile}<small>{event.version===2?(event.payload.origin==='simulated'?'Simulado':'Real'):'Origen no informado (v1)'}</small></td><td>{event.timestamp?new Date(event.timestamp).toLocaleString():`Uptime ${(event.uptime_ms/1000).toFixed(1)} s`}<small>{event.time_quality} · {event.boot_id}</small></td><td>{eventSummary(event)}</td></tr>}
    </PaginatedTable>:<p className="muted empty-line">No hay eventos recibidos para este nodo.</p>}
   </section>
   </>}
   {dialogCurrent&&<ProvisioningDialog activate={dialog.activate} manual={dialog.manual} close={()=>setDialog(null)}
    entered={()=>{setSection('cebo');setDialog(null);}} restoreFocus={()=>{
     const opener=dialog.opener;
     if(opener?.isConnected&&opener!==document.body&&!opener.matches(':disabled')){
      opener.focus();
      if(document.activeElement===opener)return;
     }
     if(ceboTab.current&&!ceboTab.current.disabled)ceboTab.current.focus();
     else generalTab.current?.focus();
    }}/>}
   <footer>Sentinel Node · Base compartida <span>Los perfiles preparados no certifican seguridad ni completan los módulos del MVP.</span></footer>
  </main>
 </div>;
}
