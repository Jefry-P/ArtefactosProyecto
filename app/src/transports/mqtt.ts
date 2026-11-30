import mqtt,{type MqttClient,type IClientOptions} from 'mqtt';
import {decodeAnyMessage,encodeAnyMessage,mqttTopic,type TopicKind} from '@sentinel/contracts';
import {bleOnly,type NodeCommand,type NodeMessage} from '../protocol';
import type {Transport,TransportSink} from './types';
export type MqttSettings={endpoint:string;deviceId:string};
type Connect=(endpoint:string,options:IClientOptions)=>MqttClient;
export function decodeTopicMessage(topic:string,bytes:Uint8Array,device:string):NodeMessage {
 const message=decodeAnyMessage(bytes);
 if(message.device_id!==device||message.type==='command')throw new Error('wrong_node');
 const kind=message.type==='event'?'events':message.type==='ack'?'acks':message.type;
 if(topic!==mqttTopic(message.version,device,kind))throw new Error('wrong_topic');
 return message;
}
export class MqttTransport implements Transport {
 readonly channel='mqtt' as const;
 private client?:MqttClient;private deviceId?:string;
 constructor(private sink:TransportSink,private connectClient:Connect=(url,options)=>mqtt.connect(url,options)){}
 async connect(settings:MqttSettings){
  await this.disconnect();
  const deviceId=settings.deviceId;
  const url=new URL(settings.endpoint);
  if(url.protocol!=='ws:'||url.username||url.password||url.search||url.hash||!url.hostname||url.port==='0')throw new Error('Usa ws://IP-DEL-PC:9001/mqtt, sin credenciales, query ni fragmento en URL.');
  if(!/^[A-Za-z0-9._:-]{1,64}$/.test(deviceId))throw new Error('ID de nodo inválido.');
  this.sink.status('mqtt','connecting');this.deviceId=deviceId;
  let stage='apertura WebSocket',closeCode:number|undefined;
  const browserSocket:Partial<IClientOptions>=typeof window!=='undefined'?{createWebsocket:(address,protocols)=>{
   const socket=new WebSocket(address,protocols);
   socket.addEventListener('open',()=>{stage='respuesta MQTT del broker';});
   socket.addEventListener('close',event=>{closeCode=event.code;});
   return socket as ReturnType<NonNullable<IClientOptions['createWebsocket']>>;
  }}:{};
  let client:MqttClient;
  try{client=this.connectClient(settings.endpoint,{...browserSocket,protocolVersion:5,clientId:`app-${crypto.randomUUID()}`,clean:true,properties:{sessionExpiryInterval:0},reconnectPeriod:0,connectTimeout:10000,queueQoSZero:false,resubscribe:false});}
  catch{this.deviceId=undefined;this.sink.status('mqtt','error');throw new Error('MQTT: no se pudo crear el WebSocket en la app.');}
  this.client=client;
  client.on('message',(topic,payload,packet)=>{
   if(this.client!==client)return;
   const topics=([1,2] as const).map(v=>mqttTopic(v,deviceId,'availability'));
   if(topics.includes(topic))return;
   try{
    const message=decodeTopicMessage(topic,payload,deviceId);
    if(packet.retain&&message.type!=='state')throw new Error('unexpected_retained');
    this.sink.message(message,'mqtt',packet.retain);
   }catch{this.sink.error('MQTT: mensaje, versión o topic incorrectos; se descartó la entrada.');}
  });
  let established=false;
  client.on('close',()=>{
   if(this.client!==client)return;
   this.sink.status('mqtt','disconnected');
   // Unexpected loss after a working session: say so, otherwise the screen just shows an old state.
   if(established){established=false;this.sink.error('MQTT: se perdió la conexión con el broker; el estado mostrado es antiguo. Vuelve a conectar MQTT.');}
  });
  client.on('error',()=>{if(this.client===client)this.sink.error('MQTT: verifica IP del PC, red, puerto y firewall local.');});
  await new Promise<void>((resolve,reject)=>{
   let finished=false;
   const fail=()=>{
    if(finished)return;finished=true;clearTimeout(timeout);
    const diagnostic=`MQTT: fallo en ${stage}${closeCode===undefined?'':` (cierre WebSocket ${closeCode})`}.`;
    client.end(true);
    if(this.client===client){this.client=undefined;this.deviceId=undefined;this.sink.status('mqtt','error');}
    reject(new Error(diagnostic));
   };
   const timeout=setTimeout(fail,12000);
   client.once('error',fail);client.once('close',fail);
   client.once('connect',()=>{
    stage='suscripción a los datos del nodo';
    const kinds:TopicKind[]=['state','availability','metrics','events','acks'];
    client.subscribe(([1,2] as const).flatMap(v=>kinds.map(kind=>mqttTopic(v,deviceId,kind))),{qos:1},(error,granted)=>{
     if(error||!granted||!granted.some(g=>g.qos!==128&&g.topic.endsWith('/state'))||this.client!==client){fail();return;}
     if(finished)return;finished=true;clearTimeout(timeout);client.removeListener('error',fail);client.removeListener('close',fail);
     established=true;this.sink.status('mqtt','connected');resolve();
    });
   });
  });
 }
 async send(message:NodeCommand){
  if(!this.client?.connected)throw new Error('MQTT desconectado.');
  if(message.device_id!==this.deviceId||bleOnly(message.payload.operation))throw new Error('Esta operación requiere BLE protegido.');
  const client=this.client;
  let interrupt!:()=>void;
  const interrupted=new Promise<never>((_,reject)=>{interrupt=()=>reject(new Error('Publicación MQTT interrumpida.'));});
  client.once('close',interrupt);
  const timer=setTimeout(interrupt,30000);
  try{await Promise.race([interrupted,client.publishAsync(mqttTopic(message.version,message.device_id,'commands'),new TextDecoder().decode(encodeAnyMessage(message)),{qos:1,retain:false,properties:{messageExpiryInterval:30}})]);}
  finally{clearTimeout(timer);client.removeListener('close',interrupt);}
 }
 async disconnect(){
  const client=this.client;this.client=undefined;this.deviceId=undefined;
  if(client){client.end(true);}
  this.sink.status('mqtt','disconnected');
 }
}
