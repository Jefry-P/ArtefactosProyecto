import type {NodeEvent} from './protocol';
type Stamp=Pick<NodeEvent,'boot_id'|'payload'>;
/**
 * A healthy node keeps numbering its journal across reboots (the firmware rebuilds the cursor from its
 * persistent ring). So an event from the node's CURRENT boot can never carry a journal_seq that is lower
 * than or equal to one already stored from an EARLIER boot. When it does, the node's journal was
 * reinitialised (USB reinstall, erased flash, or a restarted simulator) even though device_id is unchanged.
 *
 * Only events of the current boot are examined: recovery may legitimately replay older boots with lower
 * numbers after newer events were stored, and that must never look like a reset.
 */
export function journalWasReinitialized(stored:readonly Stamp[],incoming:Stamp,currentBoot:string|null|undefined):boolean{
 if(!currentBoot||incoming.boot_id!==currentBoot)return false;
 const seq=incoming.payload.journal_seq;
 return stored.some(event=>event.boot_id!==incoming.boot_id&&event.payload.journal_seq>=seq);
}
