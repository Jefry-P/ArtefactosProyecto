import {test} from 'node:test';
import assert from 'node:assert/strict';
import {validateAp,validateDoh} from '../src/features/sanitizador/configuration';
const ap={ssid:'Laboratorio',wifi_password:'fictional-test-key',ipv4:'192.168.150.1',netmask:'255.255.255.0'};
test('AP validation follows byte and private host/subnet limits',()=>{
 assert.doesNotThrow(()=>validateAp(ap));
 for(const change of [{ssid:'á'.repeat(17)},{wifi_password:'á'.repeat(32)},{wifi_password:'short'},{ipv4:'192.168.150.0'},{ipv4:'192.168.150.255'},{ipv4:'8.8.8.8'},{ipv4:'192.168.999.1'},{netmask:'255.0.255.0'},{netmask:'255.0.0.0'},{netmask:'255.255.255.254'}])assert.throws(()=>validateAp({...ap,...change}));
});
test('DoH preflight rejects private keys and unsafe endpoint forms',()=>{
 const doh={endpoint:'https://resolver.example/dns-query',ca_certificate:'-----BEGIN CERTIFICATE-----\nRklDVElPTkFM\n-----END CERTIFICATE-----'};
 assert.doesNotThrow(()=>validateDoh(doh));
 for(const endpoint of ['http://resolver.example/','https://user:pass@resolver.example/','https://resolver.example/?x=1','https://resolver.example/#x'])assert.throws(()=>validateDoh({...doh,endpoint}));
 for(const ca_certificate of ['', '-----BEGIN PRIVATE KEY-----', 'x'.repeat(1537)])assert.throws(()=>validateDoh({...doh,ca_certificate}));
});

test('configuration waits for applied, rejects errors and detects BLE loss',async()=>{
 const {nodeStore}=await import('../src/store');
 const {controller}=await import('../src/controller');
 const {runCommand}=await import('../src/actions');
 const {makeNodeCommand}=await import('../src/protocol');
 const initial=nodeStore.getState(),send=controller.send;
 const meta={version:2 as const,device_id:'test-config',boot_id:'boot-config',revision:1,uptime_ms:0,max_message_bytes:2048 as const};
 const request={operation:'sanitizador.configure_ap',args:ap} as const;
 let sequence=0;
 controller.send=async()=>{
  const c=makeNodeCommand(meta,request,'configuration-'+ ++sequence);
  nodeStore.getState().track(c,0);nodeStore.getState().sent(c.payload.command_id);
  return c.payload.command_id;
 };
 try{
  nodeStore.setState({deviceId:meta.device_id,metadata:meta,links:{ble:'connected',mqtt:'disconnected'},commands:[]});
  let done=false;
  const pending=runCommand(request,{channel:'ble',signal:new AbortController().signal}).then(()=>{done=true;});
  await new Promise(r=>setTimeout(r,0));assert.equal(done,false);
  nodeStore.setState(s=>({commands:s.commands.map(c=>({...c,status:'applied' as const}))}));
  await pending;assert.equal(done,true);
  const rejected=runCommand(request,{channel:'ble',signal:new AbortController().signal});
  const rejection=assert.rejects(rejected,/subnet_conflict/);
  await new Promise(r=>setTimeout(r,0));
  nodeStore.setState(s=>({commands:s.commands.map(c=>({...c,status:'rejected' as const,error:'subnet_conflict'}))}));
  await rejection;
  const lost=runCommand(request,{channel:'ble',signal:new AbortController().signal});
  const loss=assert.rejects(lost,/enlace o el arranque cambió/);
  await new Promise(r=>setTimeout(r,0));nodeStore.getState().setLink('ble','disconnected');await loss;
 }finally{controller.send=send;nodeStore.setState(initial,true);}
});
