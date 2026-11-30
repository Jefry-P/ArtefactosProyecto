/**
 * BLE fragment header (little endian): id u32 @0, offset u16 @4, total u16 @6, then data.
 * A continuation fragment (offset != 0) that arrives while no message is being assembled is the tail of a
 * transfer whose beginning this connection never saw (for example data still queued from a previous
 * session). It carries no usable message, so it is ignored instead of being reported as an invalid message.
 */
export function isOrphanFragment(packet:Uint8Array,assembling:boolean):boolean{
 if(assembling||packet.length<=8)return false;
 return new DataView(packet.buffer,packet.byteOffset,packet.byteLength).getUint16(4,true)!==0;
}
/** Short, non-sensitive reason shown to the user so a failure can be told apart next time. */
export function dropReason(error:unknown):'fragmento'|'nodo distinto'|'formato'{
 const code=error instanceof Error?error.message:'';
 return code==='invalid_fragment'?'fragmento':code==='wrong_node'?'nodo distinto':'formato';
}
