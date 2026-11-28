import {test} from 'node:test';
import assert from 'node:assert/strict';
import {SimulatedNode} from '../src/features/demo/simulatedNode';
import {ceboRows,whenLabel} from '../src/features/cebo/model';
import type {NodeEvent} from '../src/protocol';

test('ceboRows keeps only Cebo interactions, newest first, with origin and no credentials',()=>{
 let t=0;const node=new SimulatedNode({now:()=>t,bootId:'boot-cebo',profile:'cebo',provisioning:{configured:true}});
 const events:NodeEvent[]=[];
 for(let i=0;i<40;i++){t+=1000;for(const m of node.tick())if(m.type==='event')events.unshift(m as NodeEvent);}
 const rows=ceboRows(events);
 assert.equal(rows.length,events.length);assert.ok(rows.length>=8);
 assert.ok(rows.every(r=>r.origin==='simulated'&&/^192\.0\.2\.\d+$/.test(r.ip)));
 assert.ok(rows.every(r=>r.protocol==='telnet'?r.port===23&&r.path===null:r.port===80));
 assert.deepEqual(rows.map(r=>r.uptimeMs),[...rows.map(r=>r.uptimeMs)].sort((a,b)=>b-a));
 assert.equal(JSON.stringify(rows).includes('password'),false);
 // Non-Cebo events are ignored.
 assert.equal(ceboRows([{...events[0],payload:{...(events[0] as any).payload,name:'sanitizador.dns'}} as unknown as NodeEvent]).length,0);
});

test('whenLabel never invents a wall-clock time',()=>{
 assert.match(whenLabel({timestamp:null,uptimeMs:12000}),/Sin hora sincronizada · 12 s/);
 assert.doesNotMatch(whenLabel({timestamp:'not-a-date',uptimeMs:5000}),/Invalid/);
 assert.doesNotMatch(whenLabel({timestamp:'2026-11-26T10:00:00Z',uptimeMs:1}),/Sin hora/);
});
