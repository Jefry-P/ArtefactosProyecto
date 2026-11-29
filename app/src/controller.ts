import {nodeStore,isSessionQuery,matchingAck,type NodeStore} from './store';
import type {StoreApi} from 'zustand/vanilla';
import {EventJournal} from './journal';
import {BleTransport} from './transports/ble';
import {MqttTransport,type MqttSettings} from './transports/mqtt';
import {demoMode} from './features/demo/flag';
import {SimulatedBle} from './features/demo/simulatedBle';
import type {Channel,Transport,TransportSink} from './transports/types';
import {makeNodeCommand,bleOnly,activatesCebo,connectivityConfigured,operationAvailable,eventPage,validateMessage,type NodeRequest,type NodeMessage,type NodeMetadata} from './protocol';
type BleConnection=Transport & {connect():Promise<NodeMetadata>;readMetadata():Promise<NodeMetadata>;startPolling(refresh:()=>Promise<void>):void};
type MqttConnection=Transport & {connect(settings:MqttSettings):Promise<void>};
type Factory=(sink:TransportSink)=>{ble:BleConnection;mqtt:MqttConnection};
export class NodeController {
 readonly ble:BleConnection;readonly mqtt:MqttConnection;
 private observers=new Set<(m:NodeMessage,c:Channel)=>void>();
 observeMessages(listener:(m:NodeMessage,c:Channel)=>void){this.observers.add(listener);return()=>{this.observers.delete(listener);};}
 private resetObservers=new Set<(deviceId:string)=>void>();
 /** Called after the node's journal restarted and the previous history was archived (not deleted). */
 observeHistoryReset(listener:(deviceId:string)=>void){this.resetObservers.add(listener);return()=>{this.resetObservers.delete(listener);};}
 private liveObservers=new Set<(m:NodeMessage)=>void>();
 /** Events that are new to the journal and were not delivered by a recovery in progress. */
 observeLiveEvents(listener:(m:NodeMessage)=>void){this.liveObservers.add(listener);return()=>{this.liveObservers.delete(listener);};}
 private notifyLive(message:NodeMessage){for(const listener of this.liveObservers)try{listener(message);}catch{/* View observers must never interrupt production delivery. */}}
 private notify(message:NodeMessage,channel:Channel){for(const listener of this.observers)try{listener(message,channel);}catch{/* View observers must never interrupt production delivery. */}}
 private receiveQueue=Promise.resolve();private serial:Promise<unknown>=Promise.resolve();private sessionSeq=0;
 private bleSession=0;
 constructor(readonly store:StoreApi<NodeStore>,readonly journal:EventJournal,
  factory:Factory=sink=>({ble:new BleTransport(sink),mqtt:new MqttTransport(sink)}),private now=()=>performance.now()){
  const sink:TransportSink={
   status:(c,status)=>{
    const before=this.store.getState();
    if(c==='ble'&&(before.links.ble==='connected')!==(status==='connected'))this.bleSession++;
    before.setLink(c,status);
    if(before.links[c]==='connected'&&status!=='connected'&&before.commands.some(command=>
     !isSessionQuery(command.operation)&&['sending','pending','accepted'].includes(command.status)))this.reconcile();
   },error:e=>this.store.getState().setError(e),
   bleNotification:issue=>this.store.getState().setBleNotification(issue),
   metadata:m=>this.store.getState().noteMetadata(m,this.now()),
   message:(m,c,retained)=>{
    const session=this.bleSession;
    void this.receive(m,c,retained).catch(()=>{
     if((c!=='ble'||session===this.bleSession)&&this.store.getState().deviceId===m.device_id)
      this.store.getState().setError('No se pudo validar o guardar el historial. Repite la página; el cursor no avanza.');
    });
   },
  };
  const transports=factory(sink);this.ble=transports.ble;this.mqtt=transports.mqtt;
 }
 private reconcile(){
  if(Object.values(this.store.getState().links).includes('connected'))queueMicrotask(()=>{
   void this.send({operation:'get_state',args:{}}).catch(()=>{});
  });
 }
 async loadHistory(){const id=this.store.getState().deviceId;if(!id)return;const h=await this.journal.read(id);this.store.getState().setHistory(id,h.events,h.cursor,h.gap);}
 receive(input:NodeMessage,channel:Channel,retained=false):Promise<void>{
  const session=this.bleSession;
  const active=()=>channel!=='ble'||session===this.bleSession;
  const run=this.receiveQueue.then(async()=>{
   if(!active())return;
   const message=validateMessage(input),state=this.store.getState();if(message.device_id!==state.deviceId)return;
   if(message.type==='event'){
    if(retained)return;
    // The node restarted its journal (USB reinstall / erased flash / restarted simulator): archive the old history, never reuse its cursor.
    const reset=await this.journal.reinitializedBy(message,state.metadata?.boot_id);
    if(reset)await this.journal.archiveAfterUsb(message.device_id);
    // A page recovered with read_events replays older events as ordinary event messages: never alert on those.
    const recovering=this.store.getState().commands.some(c=>c.operation==='read_events'&&['sending','pending','accepted'].includes(c.status));
    const added=await this.journal.append(message);await this.loadHistory();
    const current=active()&&this.store.getState().deviceId===message.device_id;
    if(reset&&current){
     for(const listener of this.resetObservers)try{listener(message.device_id);}catch{/* View observers must never interrupt delivery. */}
     const boot=message.boot_id,id=message.device_id;
     queueMicrotask(()=>{const now=this.store.getState();
      if(active()&&now.deviceId===id&&now.metadata?.boot_id===boot&&Object.values(now.links).includes('connected'))
       void this.recover().catch(()=>this.store.getState().setError('Historial reiniciado; repite la recuperación por cursor.'));});
    }
    if(current){
     if(added&&!recovering)this.notifyLive(message);
     this.notify(message,channel);
    }
    return;
   }
   const pending=message.type==='ack'?matchingAck(state,message,retained):undefined;
   if(message.type==='ack'&&pending?.page&&pending.status!=='applied'&&message.payload.status==='applied'){
    const page=eventPage(message);if(!page)return;
    await this.journal.confirmPage(message.device_id,page,pending.afterCursor??0);await this.loadHistory();
    if(page.more&&page.next_cursor>(pending.afterCursor??0))queueMicrotask(()=>{
     const current=this.store.getState();
     if(active()&&current.deviceId===message.device_id&&current.metadata?.boot_id===pending.boot)
      void this.send({operation:'read_events',args:{after_cursor:page.next_cursor,limit:8}},channel).catch(()=>{
       if(active())this.store.getState().setError('La sincronización sigue pendiente; reconecta y recupera por cursor.');
      });
    });
   }
   if(!active()||this.store.getState().deviceId!==message.device_id)return;
   this.store.getState().receive(message,channel,retained,this.now());
   if(!retained)this.notify(message,channel);
   if(message.type==='ack'&&pending?.operation==='set_mode'&&message.payload.status==='rejected')this.reconcile();
  });
  this.receiveQueue=run.catch(()=>{});return run;
 }
 async connectBle(){
  const meta=await this.ble.connect();const s=this.store.getState();
  const session=this.bleSession;
  const checkSession=()=>{
   if(session!==this.bleSession||this.store.getState().links.ble!=='connected')throw new Error('BLE desconectado. Vuelve a conectar el nodo.');
  };
  checkSession();
  if(s.deviceId&&s.deviceId!==meta.device_id){this.mqttWanted=null;await this.mqtt.disconnect();}
  checkSession();
  this.store.getState().select(meta.device_id);this.store.getState().noteMetadata(meta,this.now());await this.loadHistory();
  checkSession();
  let refreshing=false;
  const refresh=async()=>{
   checkSession();
   if(refreshing)return;
   refreshing=true;
   try{await this.send({operation:'get_state',args:{}},'ble');}finally{refreshing=false;}
  };
  this.ble.startPolling(refresh);
  await refresh();
  checkSession();
  await this.recover('ble');
 }
 async connectMqtt(settings:MqttSettings){
  if(this.store.getState().deviceId&&this.store.getState().deviceId!==settings.deviceId)await this.ble.disconnect();
  this.store.getState().select(settings.deviceId);await this.loadHistory();await this.mqtt.connect(settings);
  this.mqttWanted=settings; // remembered only after a successful, explicit connection
 }
 private mqttWanted:MqttSettings|null=null;private resuming=false;
 /**
  * Back in the foreground: the OS may have closed the MQTT socket while the app was away. If the person had
  * connected MQTT and did not disconnect it, reconnect, wait for a LIVE state, then resume from the confirmed
  * cursor. Events are keyed by [device_id,message_id] and the cursor only moves forward through confirmed
  * pages, so nothing is stored twice and the cursor is never lowered.
  */
 async resume(sleep:(ms:number)=>Promise<void>=ms=>new Promise(r=>setTimeout(r,ms)),attempts=30):Promise<void>{
  const wanted=this.mqttWanted;if(!wanted||this.resuming)return;
  const before=this.store.getState();
  if(before.deviceId!==wanted.deviceId||before.links.mqtt==='connected'||before.links.mqtt==='connecting')return;
  this.resuming=true;
  try{
   await this.mqtt.connect(wanted);
   for(let i=0;i<attempts;i++){const s=this.store.getState();if(s.deviceId!==wanted.deviceId||this.mqttWanted!==wanted)return;if(!s.stale&&s.snapshot?.payload.profile==='cebo')break;await sleep(500);}
   const s=this.store.getState();
   if(s.deviceId!==wanted.deviceId||this.mqttWanted!==wanted||s.links.mqtt!=='connected')return;
   if(s.stale){s.setError('MQTT reconectado, pero aún sin estado vivo del nodo. Usa «Recuperar por cursor» cuando aparezca en vivo.');return;}
   if(s.error?.startsWith('MQTT: se perdió'))s.setError(null);
   await this.recover('mqtt');
  }catch{this.store.getState().setError('No se pudo reconectar MQTT al volver. Conecta de nuevo; el historial y el cursor siguen guardados.');}
  finally{this.resuming=false;}
 }
 send(request:NodeRequest,preferred?:Channel,signal?:AbortSignal):Promise<string>{return this.dispatch(request,preferred,true,signal);}
 private dispatch(request:NodeRequest,preferred?:Channel,allowFallback=true,signal?:AbortSignal):Promise<string>{
  const initial=this.store.getState();
  const requestedNode=initial.deviceId;
  const requestedBoot=initial.metadata?.boot_id;
  const channel=preferred??(initial.links.ble==='connected'?'ble':'mqtt');
  const session=this.bleSession;
  const checkSession=()=>{
   if(channel==='ble'&&session!==this.bleSession)throw new Error('La sesión BLE cambió. Consulta el estado antes de repetir la operación.');
  };
  const operation=this.serial.then(async()=>{
   signal?.throwIfAborted();
   let s=this.store.getState();
   checkSession();
   if(s.deviceId!==requestedNode)throw new Error('El nodo seleccionado cambió; repite la operación.');
   if(s.links[channel]!=='connected')throw new Error('Conecta un canal autorizado.');
   if(bleOnly(request.operation)&&channel!=='ble')throw new Error('Usa BLE protegido para esta operación.');
   let metadata=s.metadata,metadataAt=s.metadataAt;
   if(channel==='ble'){
    metadata=await this.ble.readMetadata();metadataAt=this.now();
    checkSession();
    if(this.store.getState().deviceId!==requestedNode||metadata.device_id!==requestedNode)throw new Error('El nodo conectado cambió; vuelve a conectar.');
    this.store.getState().noteMetadata(metadata,metadataAt);s=this.store.getState();
   }else if(s.stale||s.snapshot?.payload.profile!=='cebo')throw new Error('Espera un estado vivo de Cebo antes de enviar por MQTT.');
   if(!metadata)throw new Error('Consulta el estado del nodo antes de enviar órdenes.');
   if(requestedBoot&&metadata.boot_id!==requestedBoot&&!isSessionQuery(request.operation))throw new Error('El nodo reinició; confirma su estado y repite la operación.');
   if(!['get_state','read_events','set_time','configure_connectivity'].includes(request.operation)&&
      (s.snapshot?.boot_id!==metadata.boot_id||s.snapshot?.version!==metadata.version))throw new Error('Consulta el estado del arranque actual antes de controlar el módulo.');
   if(activatesCebo(request)){
    const configured=connectivityConfigured(s.stale?null:s.snapshot);
    if(configured===false)throw new Error('Guarda Wi-Fi y la configuración MQTT por BLE para activar Cebo.');
    if(configured===null)throw new Error('Consulta el estado actual de aprovisionamiento del nodo antes de activar Cebo.');
   }
   if(!operationAvailable(s.stale&&request.operation==='cebo.retry_mqtt'?null:s.snapshot,request))
    throw new Error('Esta función no está disponible en el estado/capacidades actuales.');
   signal?.throwIfAborted();
   const message=makeNodeCommand(metadata,request,crypto.randomUUID(),Math.floor(this.now()-metadataAt));message.seq=++this.sessionSeq;
   this.store.getState().track(message,this.now(),channel);
   try{await (channel==='ble'?this.ble:this.mqtt).send(message);checkSession();this.store.getState().sent(message.payload.command_id);}
   catch{
    this.store.getState().uncertain(message.payload.command_id);
    const other=channel==='ble'?'mqtt':'ble';
    if(allowFallback&&this.store.getState().links[other]==='connected')queueMicrotask(()=>{void this.dispatch({operation:'get_state',args:{}},other,false).catch(()=>{});});
    if(isSessionQuery(request.operation))throw new Error('Consulta interrumpida. Vuelve a consultar por un canal conectado.');
    throw new Error('Envío interrumpido. Resultado pendiente hasta recibir confirmación o consultar estado.');
   }
   return message.payload.command_id;
  });
  this.serial=operation.catch(()=>{});return operation;
 }
 async recover(channel?:Channel){await this.send({operation:'read_events',args:{after_cursor:this.store.getState().cursor,limit:8}},channel);}
 async restartHistoryAfterUsb(){
  const id=this.store.getState().deviceId;
  const disconnected=()=>id&&this.store.getState().deviceId===id&&!Object.values(this.store.getState().links).some(s=>s==='connected'||s==='connecting');
  if(!disconnected())throw new Error('Desconecta BLE y MQTT antes de registrar una reinstalación USB.');
  await this.serial;await this.receiveQueue;
  if(!disconnected())throw new Error('La conexión cambió; desconecta y vuelve a intentarlo.');
  await this.journal.archiveAfterUsb(id!);await this.loadHistory();
 }
 /** Explicit MQTT disconnection by the person: also cancels the automatic reconnection on return. */
 async disconnectMqtt(){this.mqttWanted=null;await this.mqtt.disconnect();}
 async disconnectAll(){this.mqttWanted=null;await Promise.all([this.ble.disconnect(),this.mqtt.disconnect()]);this.store.getState().setError(null);}
}
// Demo builds (VITE_SENTINEL_DEMO=1) swap ONLY the BLE transport for an in-memory simulated node and use a separate journal.
export const controller=new NodeController(nodeStore,new EventJournal(demoMode?`sentinel-journal-demo-${Date.now().toString(36)}`:undefined),demoMode?sink=>({ble:new SimulatedBle(sink),mqtt:new MqttTransport(sink)}):undefined);
export const ble=controller.ble,mqtt=controller.mqtt;
export const loadHistory=()=>controller.loadHistory();
export const connectBle=()=>controller.connectBle();
export const connectMqtt=(settings:MqttSettings)=>controller.connectMqtt(settings);
export const send=(request:NodeRequest,preferred?:Channel)=>controller.send(request,preferred);
export const recover=(channel?:Channel)=>controller.recover(channel);
export const disconnectAll=()=>controller.disconnectAll();
export type {PageResult} from './protocol';
