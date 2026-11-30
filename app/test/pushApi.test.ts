import test from 'node:test';
import assert from 'node:assert/strict';
import {pushApi,pushReference,nativePushReference,serverUrl} from '../src/features/notifications/pushApi';
const binding={url:'https://localhost:8443',deviceId:'node-a',installationId:'install-a'},key='a'.repeat(64);
test('push: rejects unsafe endpoints and untrusted notification fields',()=>{
 for(const url of ['http://localhost','https://user:pass@localhost','https://localhost/path','https://localhost/?key=x'])assert.throws(()=>serverUrl(url));
 assert.equal(serverUrl(binding.url),binding.url);
 const ref={device_id:'node-a',event_id:'event-a',route:'cebo',severity:'warning'};
 assert.deepEqual(pushReference(ref),{deviceId:'node-a',eventId:'event-a'});
 for(const value of [{...ref,route:'settings'},{...ref,severity:'other'},{...ref,token:'secret'},null])assert.equal(pushReference(value),null);
});
test('push: registration, token replacement, status and deletion use authenticated contract',async()=>{
 const calls:{url:string;init:RequestInit}[]=[];
 const request=(async(url:RequestInfo|URL,init?:RequestInit)=>{calls.push({url:String(url),init:init!});return new Response(JSON.stringify({device_id:binding.deviceId,installation_id:binding.installationId,status:init?.method==='DELETE'?'removed':'registered'}));}) as typeof fetch;
 const api=pushApi(binding,key,request);await api.register('token-one');await api.register('token-two');await api.remove();
 assert.equal(JSON.parse(String(calls[1].init.body)).token,'token-two');assert.equal(calls[0].init.redirect,'error');assert.equal((calls[0].init.headers as Record<string,string>).Authorization,`Bearer ${key}`);assert.equal(calls[2].url,binding.url+'/v1/registrations/install-a');assert.equal(calls[2].init.body,undefined);
});
test('push: cross-node responses and errors do not expose credentials or provider text',async()=>{
 const wrong=(async()=>new Response(JSON.stringify({device_id:'node-other',installation_id:'install-a',status:'registered'}))) as typeof fetch;
 await assert.rejects(pushApi(binding,key,wrong).register('token-one'));
 const denial=(async()=>new Response('SECRET provider payload',{status:403})) as typeof fetch;
 await assert.rejects(pushApi(binding,key,denial).register('token-one'),e=>e instanceof Error&&e.message==='La credencial no corresponde al nodo.');
 const failure=(async()=>{throw new Error('SECRET token-one');}) as typeof fetch;
 await assert.rejects(pushApi(binding,key,failure).register('token-one'),e=>e instanceof Error&&!e.message.includes('SECRET')&&!e.message.includes('token-one'));
});

test('push: Android tap accepts FCM delivery metadata without accepting extra event fields',()=>{
 const data={device_id:'node-a',event_id:'event-a',route:'cebo',severity:'warning','google.sent_time':123,'google.ttl':3600,'gcm.n.analytics_data':{},from:'sender',collapse_key:'app'};
 assert.deepEqual(nativePushReference(data),{deviceId:'node-a',eventId:'event-a'});
 assert.equal(nativePushReference({...data,token:'secret'}),null);
 assert.equal(nativePushReference({...data,event_id:'bad id'}),null);
 assert.equal(nativePushReference({...data,route:'settings'}),null);
});
