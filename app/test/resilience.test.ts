import {test} from 'node:test';
import assert from 'node:assert/strict';
import {journalWasReinitialized} from '../src/journalReset';
import {isOrphanFragment,dropReason} from '../src/transports/fragments';
const stamp=(boot_id:string,journal_seq:number)=>({boot_id,payload:{journal_seq}}) as never;
test('a current-boot event numbered at or below an earlier boot proves the node journal restarted',()=>{
 assert.equal(journalWasReinitialized([stamp('old',120),stamp('old',119)],stamp('new',1),'new'),true);
 assert.equal(journalWasReinitialized([stamp('old',5)],stamp('new',5),'new'),true);
});
test('a normal reboot keeps counting, so it never looks like a reset',()=>{
 assert.equal(journalWasReinitialized([stamp('old',5)],stamp('new',6),'new'),false);
 assert.equal(journalWasReinitialized([stamp('new',6)],stamp('new',2),'new'),false,'same boot: out-of-order replay only');
 assert.equal(journalWasReinitialized([],stamp('new',1),'new'),false);
});
test('replaying an older boot after newer events were stored is not a reset',()=>{
 assert.equal(journalWasReinitialized([stamp('new',300)],stamp('old',290),'new'),false);
});
test('without a known current boot nothing is declared a reset',()=>{
 assert.equal(journalWasReinitialized([stamp('old',50)],stamp('new',1),undefined),false);
 assert.equal(journalWasReinitialized([stamp('old',50)],stamp('new',1),null),false);
});
function packet(offset:number,data=4,id=7,total=40){
 const bytes=new Uint8Array(8+data),view=new DataView(bytes.buffer);
 view.setUint32(0,id,true);view.setUint16(4,offset,true);view.setUint16(6,total,true);return bytes;
}
test('only a continuation fragment with no message in progress is an orphan',()=>{
 assert.equal(isOrphanFragment(packet(0),false),false,'first fragment starts a message');
 assert.equal(isOrphanFragment(packet(12),false),true,'tail of an unseen transfer');
 assert.equal(isOrphanFragment(packet(12),true),false,'continuation of the message being assembled');
 assert.equal(isOrphanFragment(new Uint8Array(8),false),false,'malformed packets still reach the assembler and are reported');
});
test('a subarray view is read from its own offset',()=>{
 const outer=new Uint8Array(20);outer.set(packet(12),3);
 assert.equal(isOrphanFragment(outer.subarray(3,3+12),false),true);
});
test('drop reasons are short categories without payload text',()=>{
 assert.equal(dropReason(new Error('invalid_fragment')),'fragmento');
 assert.equal(dropReason(new Error('wrong_node')),'nodo distinto');
 assert.equal(dropReason(new Error('{"secret":"x"}')),'formato');
 assert.equal(dropReason('not an error'),'formato');
});
