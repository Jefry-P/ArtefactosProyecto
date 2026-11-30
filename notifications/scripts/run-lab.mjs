import {createServer} from 'node:https';
import {readFileSync,existsSync,writeFileSync} from 'node:fs';
import {resolve,dirname} from 'node:path';
import {fileURLToPath} from 'node:url';
import {loadConfig} from '../src/config.js';
import {createService} from '../src/service.js';
const dir=resolve(dirname(fileURLToPath(import.meta.url)),'../config');
const config=loadConfig(resolve(dir,'notifications.json'));
const receiptFile=resolve(dir,'webhook-receipts.json');
const receipts=existsSync(receiptFile)?JSON.parse(readFileSync(receiptFile,'utf8')):[];
const receiver=createServer({cert:readFileSync(config.statusApi.tls.certFile),key:readFileSync(config.statusApi.tls.keyFile)},(req,res)=>{
 if(req.method!=='POST'||req.url!=='/sentinel'){res.writeHead(404).end();return;}
 if(existsSync(resolve(dir,'webhook-down'))){res.writeHead(503).end();return;}
 let body='',size=0;req.on('data',chunk=>{size+=chunk.length;if(size>8192){req.destroy();return;}body+=chunk;});
 req.on('end',()=>{try{const event=JSON.parse(body);if(typeof event.event_id!=='string'||!config.nodes.some(n=>n.deviceId===event.device_id))throw 0;
 const id=event.device_id+':'+event.event_id;
 if(!receipts.includes(id)){receipts.push(id);if(receipts.length>512)receipts.shift();writeFileSync(receiptFile,JSON.stringify(receipts),{mode:0o600});console.log(JSON.stringify({msg:'webhook_received',device_id:event.device_id,event_id:event.event_id,count:receipts.length}));}
 res.writeHead(204).end();}catch{res.writeHead(400).end();}});
});
await new Promise((ok,fail)=>{receiver.once('error',fail);receiver.listen(9443,'127.0.0.1',ok);});
const service=createService(config);
try{await service.start();console.log(JSON.stringify({msg:'laboratory_started',port:8443,push:service.health().push}));}catch{receiver.close();console.error('No se pudo iniciar el servicio. Revisa puertos y configuración.');process.exit(1);}
let stopping=false;async function stop(){if(stopping)return;stopping=true;await service.stop();receiver.close(()=>process.exit(0));}
process.on('SIGINT',stop);process.on('SIGTERM',stop);
