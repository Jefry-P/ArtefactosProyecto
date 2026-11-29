import {createStore} from 'zustand/vanilla';
import type {V2Network,V2Ssid,V2Detector,V2EscudoMetricValues} from '@sentinel/contracts';
import type {NodeController} from '../../controller';
import {ackMatches,type NodeEvent,type NodeRequest} from '../../protocol';

export const detectorLabels:Record<V2Detector,string>={deauth_burst:'Ráfaga de desautenticación',suspicious_disconnect:'Desconexión sospechosa',evil_twin:'Posible Evil Twin',karma_indication:'Indicio de Karma'};
export const ssidLabel=(ssid:V2Ssid)=>typeof ssid==='string'?(ssid||'SSID oculto'):`SSID hexadecimal: ${ssid.value}`;
export function detections(events:NodeEvent[]){return events.filter(e=>e.version===2&&e.payload.name==='escudo.detection');}
export type Sample={id:string;uptime:number;interval:number;values:V2EscudoMetricValues};
type Catalog={scanId:string|null;networks:V2Network[];next:string|null;loaded:boolean};
export type EscudoView=Catalog&{samples:Sample[];scanning:boolean;loadingMore:boolean;error:string|null};
const emptyCatalog:Catalog={scanId:null,networks:[],next:null,loaded:false};
const busy={scanning:false,loadingMore:false};
const SCAN_TIMEOUT=35000;
const PAGE_TIMEOUT=20000;
type Attempt={id:string|null;timer:ReturnType<typeof setTimeout>};
type Page=Attempt&{scanId:string;after:string|null};
type ScanRequest=Extract<NodeRequest,{operation:'escudo.scan'|'escudo.networks'}>;

// The controller owns delivery and polling. This session owns the scan and catalog lifecycle.
export function createEscudoSession(controller:NodeController){
 const view=createStore<EscudoView>(()=>({...emptyCatalog,...busy,samples:[],error:null}));
 let scanNetworks=()=>{},loadMore=()=>{};

 function start(){
  let session='',metricId='',active=true;
  let scan:Attempt|null=null,page:Page|null=null;
  let catalog=emptyCatalog,error:string|null=null;
  let attemptedFirst=false,observedRunning:string|null=null;
  let resumeAfter:string|null|undefined;
  const consumed=new Set<string>();
  const refreshed=new Set<string>();
  const dispatches:{operation:ScanRequest['operation'];attempt:Attempt}[]=[];
  let connected=false,awaitingState=controller.store.getState().snapshot;
  let waitForFreshState=false;

  const current=()=>{
   const s=controller.store.getState(),snapshot=s.snapshot;
   const live=s.links.ble==='connected'&&!s.stale&&snapshot?.boot_id===s.metadata?.boot_id&&
    (!waitForFreshState||snapshot!==awaitingState);
   return live&&snapshot?.version===2&&snapshot.payload.profile==='escudo'?snapshot.payload:null;
  };
  const publish=()=>{
   const scanning=!!scan||page?.after===null,loadingMore=!!page&&page.after!==null;
   const v=view.getState();
   if(v.networks!==catalog.networks||v.scanId!==catalog.scanId||v.loaded!==catalog.loaded||v.next!==catalog.next||
      v.scanning!==scanning||v.loadingMore!==loadingMore||v.error!==error)
    view.setState({...catalog,scanning,loadingMore,error});
  };
  const finishScan=()=>{if(scan)clearTimeout(scan.timer);scan=null;};
  const finishPage=()=>{if(page)clearTimeout(page.timer);page=null;};
  const resetCatalog=(scanId:string|null)=>{
   finishPage();catalog={...emptyCatalog,scanId};attemptedFirst=false;resumeAfter=undefined;consumed.clear();
  };

  function send(request:ScanRequest,attempt:Attempt){
   const dispatch={operation:request.operation,attempt};
   dispatches.push(dispatch);
   return controller.send(request,'ble').finally(()=>{
    const index=dispatches.indexOf(dispatch);
    if(index!==-1)dispatches.splice(index,1);
   });
  }
  function requestPage(scanId:string,after:string|null){
   error=null;
   if(after===null)attemptedFirst=true;
   const task:Page={scanId,after,id:null,timer:setTimeout(()=>{
    if(page!==task)return;
    finishPage();error='La consulta de redes no recibió respuesta a tiempo.';publish();
   },PAGE_TIMEOUT)};
   page=task;
   queueMicrotask(()=>{
    if(page!==task)return;
    void send({operation:'escudo.networks',args:{after,limit:4}},task).catch(()=>{
     if(page!==task)return;
     finishPage();error='No se pudo consultar el catálogo por BLE.';publish();
    });
   });
  }
  function beginScan(id:string|null){
   const task:Attempt={id,timer:setTimeout(()=>{
    if(scan!==task)return;
    finishScan();error='No se pudo confirmar el escaneo a tiempo. Consulta el estado antes de reintentar.';publish();
   },SCAN_TIMEOUT)};
   scan=task;
   return task;
  }
  scanNetworks=()=>{
   const p=current();
   if(scan||page||p?.phase!=='ready'||p.module.scan_status==='running')return;
   error=null;
   const task=beginScan(null);publish();
   void send({operation:'escudo.scan',args:{}},task).catch(e=>{
    if(scan!==task)return;
    // A write can be interrupted even if the node started the scan. Reconcile by id.
    if(task.id&&(waitForFreshState||current()?.module.scan_id===task.id))return;
    finishScan();error=e instanceof Error?e.message:'No se pudo iniciar el escaneo por BLE.';publish();
   });
  };
  loadMore=()=>{
   const p=current();
   if(scan||page||p?.phase!=='ready'||p.module.scan_status!=='complete'||
      !catalog.scanId||p.module.scan_id!==catalog.scanId||catalog.next===null)return;
   requestPage(catalog.scanId,catalog.next);publish();
  };

  function sync(){
   const s=controller.store.getState();
   const key=JSON.stringify([s.deviceId,s.metadata?.boot_id??s.snapshot?.boot_id]);
   if(session!==key){
    const interrupted=Boolean(scan||page);
    session=key;metricId='';view.setState({samples:[]});
    finishScan();resetCatalog(null);observedRunning=null;refreshed.clear();
    error=interrupted?'La consulta se interrumpió porque cambió el nodo o el arranque.':null;
   }
   if(connected&&s.links.ble!=='connected'){
    waitForFreshState=true;awaitingState=s.snapshot;
    if(page){
     resumeAfter=page.after;
     finishPage();error='La consulta de redes se interrumpió. Se retomará al reconectar BLE.';
    }else if(!catalog.loaded)attemptedFirst=false;
   }
   connected=s.links.ble==='connected';
   const p=current();
   if(!p){
    if(connected&&!s.stale&&s.snapshot?.boot_id===s.metadata?.boot_id&&
       (!waitForFreshState||s.snapshot!==awaitingState)){
     if(scan||page)error='La consulta se interrumpió al salir de Escudo.';
     finishScan();resetCatalog(null);observedRunning=null;
    }
    publish();return;
   }
   waitForFreshState=false;
   const {scan_id:id,scan_status:status}=p.module;
   if(id!==catalog.scanId)resetCatalog(id);
   if(id&&status==='running'&&observedRunning!==id){
    observedRunning=id;
    if(!scan)beginScan(id);
   }
   if(id&&scan?.id===id&&(status==='complete'||status==='error')){
    finishScan();
    error=status==='error'?'El nodo informó un error durante el escaneo.':null;
   }
   if(!scan&&!page&&p.phase==='ready'&&status==='complete'&&id){
    if(resumeAfter!==undefined){
     const after=resumeAfter;resumeAfter=undefined;
     requestPage(id,after);
    }else if(!catalog.loaded&&!attemptedFirst)requestPage(id,null);
   }
   publish();
  }
  const unsub=controller.store.subscribe((state,previous)=>{
   // track() precedes delivery, which can confirm a command before send() resolves.
   const command=state.commands.at(-1);
   if(command?.channel==='ble'&&command.status==='sending'&&command.id!==previous.commands.at(-1)?.id){
    const index=dispatches.findIndex(dispatch=>dispatch.operation===command.operation);
    if(index!==-1)dispatches.splice(index,1)[0].attempt.id=command.id;
   }
   sync();
  });
  const off=controller.observeMessages((m,channel)=>{
   const s=controller.store.getState();
   if(channel!=='ble'||!connected||m.version!==2||m.boot_id!==s.metadata?.boot_id||m.device_id!==s.deviceId)return;
   if(m.type==='metrics'&&m.payload.scope==='escudo'&&s.metrics.escudo?.message_id===m.message_id&&m.message_id!==metricId){
    metricId=m.message_id;
    const {values,interval_ms:interval}=m.payload;
    view.setState(v=>({samples:[...v.samples,{id:m.message_id,uptime:m.uptime_ms,interval,values}].slice(-60)}));
   }
   if(m.type!=='ack')return;
   const cmd=s.commands.find(c=>c.id===m.payload.command_id);
   if(!cmd||cmd.channel!=='ble'||!ackMatches(cmd.correlation,cmd.version,cmd.operation,cmd.boot,cmd.expectedRevision,m))return;
   if(cmd.id===scan?.id&&m.payload.status==='rejected'){
    finishScan();error=`El nodo rechazó el escaneo (${m.payload.error??'sin detalle'}).`;
    publish();return;
   }
   if(page&&cmd.id===page.id){
    const result=m.payload.result,p=current();
    if(m.payload.status==='rejected'){
     finishPage();error=`El nodo rechazó la consulta de redes (${m.payload.error??'sin detalle'}).`;
    }else if(m.payload.status==='applied'&&cmd.status==='applied'&&result?.kind==='escudo.networks'&&
             p?.module.scan_status==='complete'&&p.module.scan_id===page.scanId&&result.scan_id===page.scanId){
     if(page.after!==null)consumed.add(page.after);
     const rows=new Map(catalog.networks.map(n=>[n.bssid,n]));
     for(const network of result.networks)rows.set(network.bssid,network);
     const next=result.more?result.next:null;
     catalog={...catalog,networks:[...rows.values()],next:next&&!consumed.has(next)?next:null,loaded:true};
     if(next&&consumed.has(next))error='El nodo devolvió un cursor de redes repetido.';
     finishPage();
    }
    publish();
   }
   if(m.payload.status==='applied'&&cmd.status==='applied'&&
      ['set_mode','escudo.scan','escudo.select_target','escudo.capture_start','escudo.capture_stop'].includes(cmd.operation)&&!refreshed.has(cmd.id)){
    refreshed.add(cmd.id);if(refreshed.size>64)refreshed.delete(refreshed.values().next().value!);
    queueMicrotask(()=>{
     if(active)void controller.send({operation:'get_state',args:{}},'ble').catch(()=>{});
    });
   }
  });
  sync();
  return()=>{
   active=false;unsub();off();finishScan();finishPage();
   scanNetworks=()=>{};loadMore=()=>{};
  };
 }
 return {view,start,scanNetworks:()=>scanNetworks(),loadMore:()=>loadMore()};
}
