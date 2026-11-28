import type {V2EventOrigin} from '@sentinel/contracts';
import type {NodeEvent} from '../../protocol';

export type CeboRow={
 id:string;ip:string;protocol:'http'|'telnet';port:number;interaction:string;path:string|null;
 count:number;windowMs:number;suspicion:'informational'|'medium'|'high';severity:'info'|'warning'|'critical';
 evidence:string[];origin:V2EventOrigin;timestamp:string|null;uptimeMs:number;
};
/** Cebo interactions from the journal, newest first (the store keeps events newest first).
 *  The contract carries no usernames or passwords, so none can be shown. */
export function ceboRows(events:NodeEvent[]):CeboRow[]{
 const rows:CeboRow[]=[];
 for(const event of events){
  if(event.version!==2)continue;
  const payload=event.payload;
  if(payload.name!=='cebo.interaction')continue;
  const d=payload.details;
  rows.push({id:event.message_id,ip:d.source_ipv4,protocol:d.protocol,port:d.destination_port,interaction:d.interaction,path:d.path,
   count:d.count,windowMs:d.window_ms,suspicion:d.suspicion,severity:payload.severity,evidence:[...d.evidence],origin:payload.origin,
   timestamp:event.timestamp,uptimeMs:event.uptime_ms});
 }
 return rows;
}
/** Wall-clock time only when the node reported one; otherwise the honest "not synchronized" label. */
export function whenLabel(row:Pick<CeboRow,'timestamp'|'uptimeMs'>):string{
 if(row.timestamp){const date=new Date(row.timestamp);if(!Number.isNaN(date.getTime()))return date.toLocaleString('es');}
 return `Sin hora sincronizada · ${(row.uptimeMs/1000).toFixed(0)} s desde el arranque`;
}
