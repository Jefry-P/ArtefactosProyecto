import {useStore} from 'zustand';
import {alertStore} from './alerts';
import './notifications.css';
export default function AlertsPanel({onOpenCebo}:{onOpenCebo:()=>void}){
 const state=useStore(alertStore);
 if(!state.alerts.length)return null;
 return <section className="card alerts-card" aria-live="polite">
  <div className="section-top"><div><p className="eyebrow">ALERTAS EN LA APP</p><h2>Actividad reciente</h2></div>
   <span className={'badge '+(state.unread?'warning':'')}>{state.unread} sin leer</span></div>
  <div className="alerts-actions"><button className="subtle" onClick={onOpenCebo}>Abrir Cebo</button><button className="subtle" disabled={!state.unread} onClick={()=>state.markAllRead()}>Marcar como leídas</button></div>
  <ul className="alert-list">{state.alerts.slice(0,5).map(a=><li key={a.key} className={'alert-item'+(a.read?'':' unread')}>
   <div className="alert-tags"><span className={'badge '+(a.severity==='critical'?'warning':'')}>{a.simulated?'SIMULADA':a.severity==='critical'?'REVISAR':'AVISO'}</span>{!a.read&&<span className="badge good">Nueva</span>}</div>
   <strong>{a.title}</strong>
   <p className="alert-body">{a.body}</p>
   <div className="alert-item-actions"><button className="subtle" onClick={()=>state.dismiss(a.key)}>Descartar</button></div>
  </li>)}</ul>
  <p className="muted alerts-note">Son indicios para revisar, no ataques confirmados. Solo avisan con la app abierta; el historial del nodo es el registro confirmado.</p>
 </section>;
}
