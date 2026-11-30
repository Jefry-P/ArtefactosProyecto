import {useStore} from 'zustand';
import {systemAlerts} from './instance';
import './notifications.css';
export default function SystemAlertsControl(){
 const {permission,error}=useStore(systemAlerts.store);
 if(permission==='unsupported')return null;
 return <section className="card system-alerts">
  <div className="section-top"><div><p className="eyebrow">SOLO CON LA APP EN USO</p><h2>Notificaciones del sistema</h2></div>
   <span className={'badge '+(permission==='granted'?'good':permission==='denied'?'warning':'')}>{permission==='granted'?'Activadas':permission==='denied'?'Denegadas':'Sin permitir'}</span></div>
  {permission==='granted'
   ?<p>Activadas. Las alertas de Cebo también aparecen en la barra del sistema, con la etiqueta SIMULADA cuando el evento es simulado.</p>
   :permission==='denied'
    ?<p>Permiso denegado. La app sigue funcionando y las alertas se ven en el panel. Para activarlas, habilita las notificaciones de Sentinel en los ajustes de Android.</p>
    :<><p>Las alertas solo se ven dentro de la app. Puedes permitir que además aparezcan en la barra del sistema.</p><div className="card-actions"><button className="subtle" onClick={()=>void systemAlerts.enable()}>Permitir notificaciones</button></div></>}
  {error&&<p className="notice" role="status">{error}</p>}
  <p className="muted">Son notificaciones locales: solo salen mientras la app está abierta o recién salió. Android puede suspender o cerrar la conexión en segundo plano, y entonces no llegan avisos. Para recibir con la app cerrada, configura el registro en «Push con la app cerrada».</p>
 </section>;
}
