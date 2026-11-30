// Laboratorio autorizado: configuración privada y certificado para la IP LAN del PC.
import {mkdirSync,existsSync,readFileSync,writeFileSync,copyFileSync} from 'node:fs';
import {resolve,dirname} from 'node:path';
import {fileURLToPath} from 'node:url';
import {networkInterfaces} from 'node:os';
import {execFileSync} from 'node:child_process';
import {randomBytes,createHash} from 'node:crypto';
const root=resolve(dirname(fileURLToPath(import.meta.url)),'..'),dir=resolve(root,'config');
const flag=process.argv.indexOf('--ip');
let entries=[];
if(flag<0){try{entries=Object.entries(networkInterfaces());}catch{throw new Error('No se pudo detectar la red. Indica --ip con la IPv4 LAN del PC.');}}
const addresses=entries.sort(([a],[b])=>Number(!/wi-?fi/i.test(a))-Number(!/wi-?fi/i.test(b))).flatMap(([,rows])=>(rows??[]).filter(r=>r.family==='IPv4'&&!r.internal).map(r=>r.address));
const ip=flag>=0?process.argv[flag+1]:addresses.find(a=>/^192\.168\./.test(a))??addresses.find(a=>/^10\./.test(a));
if(!ip||!/^\d{1,3}(\.\d{1,3}){3}$/.test(ip)||ip.split('.').some(n=>+n>255))throw new Error('Indica --ip con la IPv4 LAN actual del PC.');
mkdirSync(dir,{recursive:true});
if(!existsSync(resolve(dir,'fcm-service-account.json')))throw new Error('Falta config/fcm-service-account.json.');
const configFile=resolve(dir,'notifications.json');
if(existsSync(configFile))throw new Error('Ya existe configuración. No se sobrescribió; conserva su credencial.');
const cert=resolve(dir,'lab-ca.crt'),key=resolve(dir,'lab-ca.key');
if(existsSync(cert)||existsSync(key))throw new Error('Ya existen certificados de laboratorio; no se sobrescribieron.');
execFileSync('openssl',['req','-x509','-newkey','rsa:2048','-nodes','-keyout',key,'-out',cert,'-days','30','-subj','/CN=Sentinel Laboratory CA','-addext','basicConstraints=critical,CA:TRUE','-addext',`subjectAltName=IP:${ip},IP:127.0.0.1,DNS:localhost`],{stdio:'ignore'});
copyFileSync(cert,resolve(dir,'sentinel-lab-ca.crt'));
const bearer=randomBytes(32).toString('hex');
writeFileSync(resolve(dir,'client-bearer.txt'),bearer+'\n',{mode:0o600,flag:'wx'});
const config={mqtt:{url:'mqtt://127.0.0.1:1883',client_id:'sentinel-notifications-lab'},nodes:[{device_id:'node-441bf68c6658',token_sha256:createHash('sha256').update(bearer).digest('hex')}],alerts:{min_severity:'warning',include_simulated:false,repeat_window_ms:30000},webhook:{url:'https://127.0.0.1:9443/sentinel',timeout_ms:5000,ca_file:cert},push:{credential_file:resolve(dir,'fcm-service-account.json'),ttl_seconds:3600},status_api:{host:'0.0.0.0',port:8443,tls:{cert_file:cert,key_file:key},cors_origins:['http://localhost','https://localhost','capacitor://localhost']},state_dir:resolve(dir,'state')};
writeFileSync(configFile,JSON.stringify(config,null,2)+'\n',{mode:0o600,flag:'wx'});
console.log(`Configuración creada. API: https://${ip}:8443`);
console.log('CA pública para instalar en Android: notifications/config/sentinel-lab-ca.crt');
console.log('Credencial para el formulario: notifications/config/client-bearer.txt (no compartir).');
