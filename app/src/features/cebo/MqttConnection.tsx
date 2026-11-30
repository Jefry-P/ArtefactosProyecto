import {useState,type FormEvent} from 'react';
import {useStore} from 'zustand';
import {nodeStore} from '../../store';
import {controller} from '../../controller';
import {useAction} from '../../actions';
export default function MqttConnection(){
 const s=useStore(nodeStore),[error,setError]=useState<string|null>(null);
 const {busy,run}=useAction(setError);
 const connecting=s.links.mqtt==='connecting';
 function submit(e:FormEvent<HTMLFormElement>){
  e.preventDefault();const data=new FormData(e.currentTarget),deviceId=s.deviceId;
  if(!deviceId){setError('Selecciona primero el nodo por BLE.');return;}
  nodeStore.getState().setError(null);
  void run('connect',()=>controller.connectMqtt({deviceId,endpoint:String(data.get('endpoint')??'').trim()}));
 }
 return <section className="card"><p className="eyebrow">TELÉFONO → BROKER</p><h2>MQTT de la app</h2>
 <dl className="facts"><div><dt>Conexión de este teléfono</dt><dd>{s.links.mqtt==='connected'?'Conectada al broker':connecting?'Conectando…':s.links.mqtt==='error'?'Error':'Desconectada'}</dd></div><div><dt>Nodo seleccionado</dt><dd>{s.deviceId??'Conecta primero por BLE'}</dd></div></dl>
 <p className="muted">Es independiente de «MQTT en nodo». El teléfono usa WebSocket (puerto 9001); la placa usa MQTT (puerto 1883). Conectar al broker no confirma que el nodo esté enviando datos.</p>
 <form onSubmit={submit}><fieldset disabled={!!busy||connecting||s.links.mqtt==='connected'||!s.deviceId}>
 <label className="field"><span>Dirección WebSocket del broker</span><input required name="endpoint" type="url" placeholder="ws://IP-DEL-PC:9001/mqtt"/></label>
 <button type="submit" aria-busy={!!busy||connecting}>{connecting?'Conectando…':'Conectar MQTT de la app'}</button></fieldset></form>
 <div className="card-actions"><button className="subtle" disabled={!!busy||!['connected','connecting','error'].includes(s.links.mqtt)} onClick={()=>void run('disconnect',()=>controller.disconnectMqtt())}>Desconectar MQTT de la app</button></div>
 {error&&<p className="inline-error" role="alert">{error}</p>}
 <p className="muted">Usa la IP actual de la computadora. Teléfono, placa y broker deben poder comunicarse en la LAN autorizada. No introduzcas contraseñas en la URL. Si se pierde el enlace, revisa la red y vuelve a conectar. Los eventos repetidos se deduplican por identidad.</p>
 </section>;
}
