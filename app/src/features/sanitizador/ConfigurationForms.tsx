import {useState,type FormEvent} from 'react';
import {useStore} from 'zustand';
import {nodeStore} from '../../store';
import {runCommand,useAction} from '../../actions';
import {validateAp,validateDoh} from './configuration';
import type {NodeRequest} from '../../protocol';

function ConfigurationForm({kind,enabled,reason}:{kind:'ap'|'doh';enabled:boolean;reason:string}){
 const [error,setError]=useState<string|null>(null),[success,setSuccess]=useState('');
 const {busy,run}=useAction(setError);
 async function submit(e:FormEvent<HTMLFormElement>){
  e.preventDefault();const form=e.currentTarget,data=new FormData(form);
  const request:NodeRequest=kind==='ap'?{operation:'sanitizador.configure_ap',args:{ssid:String(data.get('ssid')??''),wifi_password:String(data.get('wifi_password')??''),ipv4:String(data.get('ipv4')??'').trim(),netmask:String(data.get('netmask')??'').trim()}}:
   {operation:'sanitizador.configure_doh',args:{endpoint:String(data.get('endpoint')??'').trim(),ca_certificate:String(data.get('ca_certificate')??'').trim()}};
  const clear=()=>{if(request.operation==='sanitizador.configure_ap')request.args.wifi_password='';};
  if(kind==='ap'){(form.elements.namedItem('wifi_password') as HTMLInputElement).value='';data.delete('wifi_password');}
  nodeStore.getState().setError(null);setSuccess('');
  try{await run(request.operation,async signal=>{
   if(request.operation==='sanitizador.configure_ap')validateAp(request.args);else if(request.operation==='sanitizador.configure_doh')validateDoh(request.args);
   await runCommand(request,{channel:'ble',signal,onSent:clear});
   if(!signal.aborted)setSuccess(kind==='ap'?'El nodo confirmó que guardó el punto de acceso. Guardarlo no inicia la pasarela.':'El nodo confirmó que guardó DoH. Comprueba DNS / DoH con la pasarela en ejecución.');
  });}finally{clear();}
 }
 return <section className="card"><p className="eyebrow">CONFIGURACIÓN POR BLE PROTEGIDO</p><h2>{kind==='ap'?'Punto de acceso de Sentinel':'DNS sobre HTTPS (DoH)'}</h2>
 <p className="muted">{kind==='ap'?'Es la red Wi-Fi que crea la placa para los clientes de prueba.':'El resolver recibe las consultas DNS cifradas. Su CA permite validar el certificado del servidor.'}</p>
 <form onSubmit={e=>void submit(e)} onChange={()=>{setSuccess('');setError(null);}} autoComplete="off"><fieldset disabled={!enabled||!!busy}>
 {kind==='ap'?<>
 <label className="field"><span>Nombre de la red (SSID)</span><input name="ssid" required maxLength={32}/></label>
 <label className="field"><span>Contraseña del punto de acceso</span><input name="wifi_password" type="password" required minLength={8} maxLength={63} autoComplete="new-password"/></label>
 <label className="field"><span>IPv4 de la placa en esta red</span><input name="ipv4" required placeholder="192.168.150.1"/></label>
 <label className="field"><span>Máscara de red</span><input name="netmask" required placeholder="255.255.255.0"/></label>
 </>:<>
 <label className="field"><span>URL HTTPS del resolver</span><input name="endpoint" type="url" required maxLength={256} placeholder="https://resolver.example/dns-query"/></label>
 <label className="field"><span>Certificado CA público (PEM)</span><textarea name="ca_certificate" required maxLength={1536} rows={9} spellCheck={false} placeholder="-----BEGIN CERTIFICATE-----"/></label>
 </>}
 <button type="submit" aria-busy={!!busy}>{busy?'Esperando confirmación del nodo…':kind==='ap'?'Guardar punto de acceso':'Guardar configuración DoH'}</button></fieldset></form>
 {!enabled&&<p className="notice">{reason}</p>}
 {error&&<p className="inline-error" role="alert">{error}</p>}{success&&<p className="notice" role="status">{success}</p>}
 <p className="muted">{kind==='ap'?'La subred debe ser distinta de la red externa; el nodo verifica conflictos. La contraseña se limpia al enviar. Los campos vacíos no modifican la configuración anterior.':'Pega la CA correspondiente al resolver, sin claves privadas. URL sin credenciales, consulta ni fragmento. CA hasta 1536 caracteres; el mensaje completo debe caber en 2048 bytes. La placa valida el certificado.'}</p>
 </section>;
}
export default function ConfigurationForms(){
 const s=useStore(nodeStore),p=s.snapshot?.version===2?s.snapshot.payload:null;
 const mod=p?.profile==='sanitizador'?p.module:null;
 const live=s.links.ble==='connected'&&!s.stale&&s.snapshot?.boot_id===s.metadata?.boot_id;
 const enabled=live&&p?.phase==='ready'&&mod?.gateway_status==='stopped';
 const reason=!live?'Conecta por BLE y espera un estado actualizado.':p?.phase!=='ready'?'Espera a que el nodo esté listo.':'Detén la pasarela para editar esta configuración.';
 const key=JSON.stringify([s.deviceId,s.metadata?.boot_id,s.links.ble]);
 return <div className="dashboard-grid"><ConfigurationForm key={key+'ap'} kind="ap" enabled={enabled} reason={reason}/><ConfigurationForm key={key+'doh'} kind="doh" enabled={enabled} reason={reason}/></div>;
}
