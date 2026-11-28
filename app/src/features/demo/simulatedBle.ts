import type {NodeCommand,NodeMetadata} from '../../protocol';
import type {Transport,TransportSink} from '../../transports/types';
import type {V2Message} from '@sentinel/contracts';
import {SimulatedNode} from './simulatedNode';

// Replaces the Bluetooth transport ONLY in demo builds (VITE_SENTINEL_DEMO=1).
// It talks to a SimulatedNode in memory: there is no radio, no ESP32 and no real data.
type Schedule=(fn:()=>void,ms:number)=>unknown;
export type SimulatedBleOptions={node?:SimulatedNode;schedule?:Schedule;stepMs?:number;tickMs?:number;pollMs?:number};
export class SimulatedBle implements Transport {
 readonly channel='ble' as const;
 readonly node:SimulatedNode;
 private connected=false;
 private tickTimer?:ReturnType<typeof setInterval>;
 private pollTimer?:ReturnType<typeof setInterval>;
 private schedule:Schedule;private stepMs:number;private tickMs:number;private pollMs:number;
 constructor(private sink:TransportSink,options:SimulatedBleOptions={}){
  this.node=options.node??new SimulatedNode();
  this.schedule=options.schedule??((fn,ms)=>setTimeout(fn,ms));
  this.stepMs=options.stepMs??250;this.tickMs=options.tickMs??1000;this.pollMs=options.pollMs??5000;
 }
 async connect():Promise<NodeMetadata>{
  this.sink.status('ble','connecting');
  this.connected=true;
  const meta=await this.readMetadata();
  clearInterval(this.tickTimer);
  if(this.tickMs>0)this.tickTimer=setInterval(()=>this.tickOnce(),this.tickMs);
  this.sink.status('ble','connected');
  return meta;
 }
 startPolling(refresh:()=>Promise<void>){
  clearInterval(this.pollTimer);
  if(this.pollMs>0)this.pollTimer=setInterval(()=>{void refresh().catch(()=>this.sink.error('BLE simulado: no se pudo refrescar el estado.'));},this.pollMs);
 }
 async readMetadata():Promise<NodeMetadata>{
  if(!this.connected)throw new Error('BLE desconectado.');
  const meta=this.node.metadata();this.sink.metadata(meta);return meta;
 }
 async send(message:NodeCommand){
  if(!this.connected)throw new Error('BLE desconectado.');
  this.deliver(await this.node.handle(message));
 }
 /** One simulated second. Public so tests can drive time without timers. */
 tickOnce(){if(this.connected)this.deliver(this.node.tick());}
 private deliver(messages:V2Message[]){
  let delay=0;
  for(const message of messages){
   delay+=this.stepMs;
   this.schedule(()=>{if(this.connected)this.sink.message(message,'ble',false);},delay);
  }
 }
 async disconnect(){
  clearInterval(this.tickTimer);clearInterval(this.pollTimer);
  const was=this.connected;this.connected=false;
  if(was)this.sink.status('ble','disconnected');
 }
}
