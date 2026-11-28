import {test} from 'node:test';
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {channelView,deliveryErrorLabels,fetchChannelStatus,parseBaseUrl} from '../src/features/cebo/notifications';

const fixture=(name:string)=>readFileSync(new URL(`../../contracts/fixtures/v2/notifications/${name}`,import.meta.url),'utf8');
const TOKEN='FICTIONAL-NODE-CREDENTIAL-NOT-USABLE';
const DEVICE='node-example';
type Call={url:string;init:RequestInit};
function fakeFetch(respond:(call:Call)=>Response|Promise<Response>|never){
 const calls:Call[]=[];
 const impl=(async(url:string,init:RequestInit)=>{calls.push({url,init});return respond({url,init});}) as unknown as typeof fetch;
 return {impl,calls};
}
const json=(body:string,status=200,headers:Record<string,string>={})=>new Response(body,{status,headers:{'content-type':'application/json',...headers}});

test('parseBaseUrl accepts a server origin and plain HTTP only for this machine',()=>{
 assert.deepEqual(parseBaseUrl(' http://127.0.0.1:8443 '),{ok:true,origin:'http://127.0.0.1:8443'});
 assert.deepEqual(parseBaseUrl('http://localhost:8443/'),{ok:true,origin:'http://localhost:8443'});
 assert.deepEqual(parseBaseUrl('http://[::1]:8443'),{ok:true,origin:'http://[::1]:8443'});
 assert.deepEqual(parseBaseUrl('https://192.0.2.10:8443'),{ok:true,origin:'https://192.0.2.10:8443'});
 for(const raw of ['','no es una url','ftp://127.0.0.1:8443','http://192.0.2.10:8443','http://notifications.example.invalid',
  'https://user:pass@192.0.2.10:8443','https://192.0.2.10:8443/v1/status','https://192.0.2.10:8443/?device_id=x','https://192.0.2.10:8443/#x']){
  const result=parseBaseUrl(raw);
  assert.equal(result.ok,false,raw);
  if(!result.ok)assert.ok(!result.message.includes('pass'),'the message never echoes what was typed');
 }
});

test('the request carries the credential only as a Bearer header and never in the URL, cookies or referrer',async()=>{
 const {impl,calls}=fakeFetch(()=>json(fixture('status-response.valid.json')));
 const result=await fetchChannelStatus({baseUrl:'http://127.0.0.1:8443',token:TOKEN,deviceId:DEVICE,fetchImpl:impl});
 assert.equal(result.ok,true);
 assert.equal(calls.length,1);
 const {url,init}=calls[0];
 assert.equal(url,'http://127.0.0.1:8443/v1/status?device_id=node-example');
 assert.ok(!url.includes(TOKEN));
 assert.equal(init.method,'GET');
 assert.deepEqual(init.headers,{authorization:`Bearer ${TOKEN}`,accept:'application/json'});
 assert.equal(init.credentials,'omit');assert.equal(init.cache,'no-store');assert.equal(init.redirect,'error');assert.equal(init.referrerPolicy,'no-referrer');
 assert.equal(init.body,undefined);
 if(result.ok){
  assert.equal(result.status.device_id,DEVICE);
  assert.equal(result.status.channels.webhook.last_delivery?.status,'provider_accepted');
  assert.equal(result.status.channels.push.configured,false);
 }
});

test('input is validated before any request is made',async()=>{
 const {impl,calls}=fakeFetch(()=>json(fixture('status-response.valid.json')));
 for(const base of ['http://192.0.2.10:8443','nope'])assert.equal((await fetchChannelStatus({baseUrl:base,token:TOKEN,deviceId:DEVICE,fetchImpl:impl})).ok,false);
 for(const token of ['','with space','tab\there','é'.repeat(3),'x'.repeat(513)])
  assert.equal((await fetchChannelStatus({baseUrl:'http://127.0.0.1:8443',token,deviceId:DEVICE,fetchImpl:impl})).ok,false);
 assert.equal(calls.length,0);
});

test('every HTTP failure becomes a short message that never contains the credential',async()=>{
 const expected:Record<number,RegExp>={400:/rechazó la consulta/,401:/credencial no es válida/,403:/no pertenece a este nodo/,404:/no es la API de estado/,500:/falló \(código 500\)/,503:/falló \(código 503\)/,418:/inesperada \(código 418\)/};
 for(const [status,pattern] of Object.entries(expected)){
  const {impl}=fakeFetch(()=>json(`{"detail":"${TOKEN}"}`,Number(status)));
  const result=await fetchChannelStatus({baseUrl:'http://127.0.0.1:8443',token:TOKEN,deviceId:DEVICE,fetchImpl:impl});
  assert.equal(result.ok,false,status);
  if(!result.ok){assert.match(result.message,pattern,status);assert.ok(!result.message.includes(TOKEN));}
 }
});

test('network errors and timeouts are reported without details',async()=>{
 const refused=fakeFetch(()=>{throw new TypeError(`Failed to fetch ${TOKEN}`);});
 const a=await fetchChannelStatus({baseUrl:'http://127.0.0.1:8443',token:TOKEN,deviceId:DEVICE,fetchImpl:refused.impl});
 assert.equal(a.ok,false);
 if(!a.ok){assert.match(a.message,/No se pudo conectar.*CORS/);assert.ok(!a.message.includes(TOKEN));}
 const silent=fakeFetch(({init})=>new Promise<Response>((_,reject)=>init.signal!.addEventListener('abort',()=>reject(new DOMException('aborted','AbortError')))));
 const b=await fetchChannelStatus({baseUrl:'http://127.0.0.1:8443',token:TOKEN,deviceId:DEVICE,fetchImpl:silent.impl,timeoutMs:30});
 assert.equal(b.ok,false);
 if(!b.ok)assert.match(b.message,/Sin respuesta en \d+ s/);
});

test('a reply that breaks the contract, belongs to another node or is oversized is rejected',async()=>{
 const cases:Record<string,Response>={
  'another node':json(fixture('status-response.cross-node.invalid.json')),
  'secret field':json(fixture('status-response.secret.invalid.json')),
  'destination field':json(fixture('status-response.destination.invalid.json')),
  'not json':json('<html>not the API</html>'),
  'empty':json(''),
  'oversized body':json(`{"padding":"${'x'.repeat(5000)}"}`),
  'declared size':json('{}',200,{'content-length':'999999'}),
 };
 for(const [name,response] of Object.entries(cases)){
  const {impl}=fakeFetch(()=>response);
  const result=await fetchChannelStatus({baseUrl:'http://127.0.0.1:8443',token:TOKEN,deviceId:DEVICE,fetchImpl:impl});
  assert.equal(result.ok,false,name);
 }
 // The valid reply for another node is rejected when asking about this one.
 const {impl}=fakeFetch(()=>json(fixture('status-response.valid.json')));
 assert.equal((await fetchChannelStatus({baseUrl:'http://127.0.0.1:8443',token:TOKEN,deviceId:'node-other',fetchImpl:impl})).ok,false);
});

test('channelView words acceptance as provider acceptance, never as reading, and unconfigured as no delivery',()=>{
 const accepted=channelView({configured:true,pending:0,suppressed:2,last_delivery:{event_id:'boot-1:5',timestamp:'2026-11-10T12:00:00Z',status:'provider_accepted',read_status:'unknown',error:null}});
 assert.equal(accepted.delivery?.accepted,true);
 assert.match(accepted.delivery!.label,/no implica lectura/);
 assert.equal(accepted.suppressed,2);
 const failed=channelView({configured:true,pending:1,suppressed:0,last_delivery:{event_id:'boot-1:6',timestamp:'2026-11-10T12:00:01Z',status:'failed',read_status:'unknown',error:'provider_unavailable'}});
 assert.equal(failed.delivery?.accepted,false);
 assert.match(failed.delivery!.label,/Falló: Destino o proveedor no disponible/);
 assert.equal(failed.pending,1);
 const none=channelView({configured:false,pending:0,suppressed:0,last_delivery:null});
 assert.equal(none.delivery,null);assert.equal(none.configured,false);
 // Every failure code of the contract has a label.
 for(const code of ['provider_unavailable','provider_rejected','invalid_registration','rate_limited','expired','internal_error'] as const)
  assert.ok(deliveryErrorLabels[code].length>3,code);
 // An unparsable timestamp is shown as received instead of "Invalid Date".
 assert.doesNotMatch(channelView({configured:true,pending:0,suppressed:0,last_delivery:{event_id:'a',timestamp:'not-a-date',status:'provider_accepted',read_status:'unknown',error:null}}).delivery!.when,/Invalid/);
});
