import {createStore} from 'zustand/vanilla';
import type {V2AuditResult,V2Client,V2EventOrigin,V2Rule} from '@sentinel/contracts';
import type {NodeController} from '../../controller';
import {ackMatches,type NodeCommand,type NodeEvent,type NodeState} from '../../protocol';

export type SanitizadorView={clients:V2Client[];clientsNext:string|null;clientsLoaded:boolean;rules:V2Rule[];rulesNext:string|null;rulesLoaded:boolean;audit:V2AuditResult|null;auditBoot:string|null};
const empty:SanitizadorView={clients:[],clientsNext:null,clientsLoaded:false,rules:[],rulesNext:null,rulesLoaded:false,audit:null,auditBoot:null};

/** Bytes with explicit binary units (1 KiB = 1024 B). */
export function formatBytes(bytes:number):string{
 if(!Number.isFinite(bytes)||bytes<0)return 'No disponible';
 const units=['B','KiB','MiB','GiB','TiB'];let value=bytes,i=0;
 while(value>=1024&&i<units.length-1){value/=1024;i++;}
 return `${i===0?String(value):value.toFixed(value>=100?0:1)} ${units[i]}`;
}
export type AuditRow={id:string;audit:V2AuditResult;origin:V2EventOrigin};
/** Audit results delivered as events, newest first (the store keeps events newest first). */
export function auditEvents(events:NodeEvent[]):AuditRow[]{
 const rows:AuditRow[]=[];
 for(const event of events){
  if(event.version!==2)continue;
  const payload=event.payload;
  if(payload.name==='sanitizador.audit')rows.push({id:event.message_id,audit:payload.details,origin:payload.origin});
 }
 return rows;
}
export type BlockedRow={id:string;domain:string;client:string;uptimeMs:number;origin:V2EventOrigin;reason:string};
/** DNS queries the node reports as blocked. A block is a rule match, not proof of a threat. */
export function blockedDomains(events:NodeEvent[]):BlockedRow[]{
 const rows:BlockedRow[]=[];
 for(const event of events){
  if(event.version!==2)continue;
  const payload=event.payload;
  if(payload.name==='sanitizador.dns'&&payload.details.outcome==='blocked')
   rows.push({id:event.message_id,domain:payload.details.domain,client:payload.details.client_ipv4,uptimeMs:event.uptime_ms,origin:payload.origin,reason:payload.details.reason});
 }
 return rows;
}
function pageAfter(command:NodeCommand|null):string|null|undefined{
 if(!command||command.version!==2)return undefined;
 const p=command.payload;
 return p.operation==='sanitizador.clients'||p.operation==='sanitizador.rules.list'?p.args.after:undefined;
}
const REFRESH_AFTER=['sanitizador.configure_ap','sanitizador.configure_doh','sanitizador.configure_upstream','sanitizador.gateway_start','sanitizador.gateway_stop','sanitizador.audit'];

// A bounded projection of validated, correlated ACKs. The shared controller owns BLE.
export function createSanitizadorSession(controller:NodeController){
 const view=createStore<SanitizadorView>(()=>({...empty}));
 function start(){
  let session='';const seen=new Set<string>(),contexts=new Map<string,string>();
  const sync=()=>{
   const s=controller.store.getState(),boot=s.metadata?.boot_id??s.snapshot?.boot_id;
   const key=JSON.stringify([s.deviceId,boot,s.links.ble]);
   if(key!==session){session=key;view.setState({...empty});seen.clear();}
   for(const cmd of s.commands)if(!contexts.has(cmd.id))contexts.set(cmd.id,session);
   for(const id of [...contexts.keys()])if(!s.commands.some(c=>c.id===id))contexts.delete(id);
  };
  sync();const unsub=controller.store.subscribe(sync);
  const off=controller.observeMessages((m,channel)=>{
   const s=controller.store.getState();
   if(channel!=='ble'||s.links.ble!=='connected'||m.version!==2||m.type!=='ack'||m.device_id!==s.deviceId||m.boot_id!==s.metadata?.boot_id||m.payload.status!=='applied')return;
   const cmd=s.commands.find(c=>c.id===m.payload.command_id);
   if(!cmd||cmd.status!=='applied'||!ackMatches(cmd.correlation,cmd.version,cmd.operation,cmd.boot,cmd.expectedRevision,m)||seen.has(cmd.id))return;
   if(contexts.get(cmd.id)!==session)return;
   seen.add(cmd.id);if(seen.size>64)seen.delete(seen.values().next().value!);
   const result=m.payload.result,after=pageAfter(cmd.correlation),current=view.getState();
   if(result?.kind==='sanitizador.clients'&&after!==undefined){
    if(after!==null&&(!current.clientsLoaded||after!==current.clientsNext))return;
    const rows=new Map<string,V2Client>((after===null?[]:current.clients).map((c):[string,V2Client]=>[c.mac,c]));
    for(const client of result.clients)rows.set(client.mac,client);
    view.setState({clients:[...rows.values()],clientsNext:result.more?result.next:null,clientsLoaded:true});
   }
   if(result?.kind==='sanitizador.rules'&&after!==undefined){
    if(after!==null&&(!current.rulesLoaded||after!==current.rulesNext))return;
    const rows=new Map<string,V2Rule>((after===null?[]:current.rules).map((r):[string,V2Rule]=>[r.rule_id,r]));
    for(const rule of result.rules)rows.set(rule.rule_id,rule);
    view.setState({rules:[...rows.values()],rulesNext:result.more?result.next:null,rulesLoaded:true});
   }
   if(result?.kind==='sanitizador.rule'){
    const rule=result.rule;
    view.setState(v=>({rules:v.rules.some(r=>r.rule_id===rule.rule_id)?v.rules.map(r=>r.rule_id===rule.rule_id?rule:r):[...v.rules,rule]}));
   }
   if(result?.kind==='sanitizador.rule_removed'){
    const id=result.rule_id;view.setState(v=>({rules:v.rules.filter(r=>r.rule_id!==id)}));
   }
   if(result?.kind==='sanitizador.audit')view.setState({audit:result.audit,auditBoot:result.audit?m.boot_id:null});
   if(REFRESH_AFTER.includes(cmd.operation)){
    // Queue after receiving the ACK, never await a send inside the receive queue.
    queueMicrotask(()=>{void controller.send({operation:'get_state',args:{}},'ble').catch(()=>{});});
   }
  });
  return()=>{unsub();off();};
 }
 return {view,start};
}

/** Only a completed job of the current node and boot is a current result. */
export function currentAudit(snapshot:NodeState|null,view:Pick<SanitizadorView,'audit'|'auditBoot'>,events:NodeEvent[],live:boolean):{audit:V2AuditResult;origin:V2EventOrigin|null}|null{
 if(!live||snapshot?.version!==2||snapshot.payload.profile!=='sanitizador')return null;
 const mod=snapshot.payload.module;
 if(mod.audit_status!=='complete'||!mod.audit_job_id)return null;
 if(view.auditBoot===snapshot.boot_id&&view.audit?.job_id===mod.audit_job_id)return {audit:view.audit,origin:null};
 const rows=auditEvents(events.filter(e=>e.device_id===snapshot.device_id&&e.boot_id===snapshot.boot_id));
 const row=rows.find(r=>r.audit.job_id===mod.audit_job_id);
 return row?{audit:row.audit,origin:row.origin}:null;
}
