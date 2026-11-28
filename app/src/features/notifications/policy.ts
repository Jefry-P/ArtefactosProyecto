import type {NodeEvent} from '../../protocol';
export const MAX_ALERTS=50;
export type AppAlert={key:string;device_id:string;event_id:string;severity:'warning'|'critical';title:string;body:string;simulated:boolean;read:boolean};
const protocolLabel={http:'HTTP',telnet:'Telnet'} as const;
/**
 * In-app alerts (app open) cover only Cebo interactions the node itself rates warning or critical.
 * An individual connection (info) is not evidence of compromise (R-10), and other modules are not
 * covered until the team decides. Wording is deliberately neutral: a suspicion to review, never a
 * confirmed attack or vulnerability. No new identifier is created; the alert points at the original event.
 */
export function alertFor(event:NodeEvent):AppAlert|null{
 if(event.version!==2||event.payload.name!=='cebo.interaction')return null;
 const severity=event.payload.severity;
 if(severity!=='warning'&&severity!=='critical')return null;
 const simulated=event.payload.origin==='simulated';
 const d=event.payload.details;
 const repeated=d.count>1?` · ${d.count} intentos en ${Math.round(d.window_ms/1000)} s`:'';
 const base=severity==='critical'?'Actividad sospechosa repetida en Cebo: requiere revisión':'Actividad sospechosa en Cebo';
 return {key:`${event.device_id}:${event.message_id}`,device_id:event.device_id,event_id:event.message_id,severity,
  title:simulated?`${base} (simulada)`:base,
  body:`${protocolLabel[d.protocol]} · ${d.source_ipv4}:${d.source_port} · ${d.interaction}${repeated}`,simulated,read:false};
}
