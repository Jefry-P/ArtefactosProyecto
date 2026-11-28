import {useStore} from 'zustand';
import {alertStore} from './alerts';
export default function AlertsPanel({onOpenCebo}:{onOpenCebo:()=>void}){
 const state=useStore(alertStore);
 if(!state.alerts.length)return null;
 return <section className="card" aria-live="polite">
  <div className="section-top"><div><p className="eyebrow">ALERTAS EN LA APP / {state.unread} SIN LEER</p><h2>Actividad reciente</h2></div>
   <div><button className="subtle" onClick={onOpenCebo}>Abrir Cebo</button> <button className="subtle" disabled={!state.unread} onClick={()=>state.markAllRead()}>Marcar como leídas</button></div></div>
  <ul>{state.alerts.slice(0,5).map(a=><li key={a.key}><span className={'badge '+(a.severity==='critical'?'warning':'')}>{a.simulated?'SIMULADA':a.severity==='critical'?'REVISAR':'AVISO'}</span> <strong>{a.title}</strong> — {a.body}{!a.read&&' (nueva)'} <button className="subtle" onClick={()=>state.dismiss(a.key)}>Descartar</button></li>)}</ul>
  <p className="muted">Son indicios para revisar, no ataques confirmados. Solo avisan con la app abierta; el historial del nodo es el registro confirmado.</p>
 </section>;
}
