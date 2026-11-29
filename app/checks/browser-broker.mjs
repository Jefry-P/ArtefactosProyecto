// Real Chromium WS and native TCP against our authorized local lab; no physical-radio claim.
import {chromium} from 'playwright';
import {readFileSync} from 'node:fs';
import assert from 'node:assert/strict';
import mqtt from 'mqtt';
const lab={node_id:'browser-anonymous-check'};
const fixture=JSON.parse(readFileSync(new URL('../../contracts/fixtures/v2/states/cebo-lan.valid.json',import.meta.url),'utf8'));
fixture.device_id=lab.node_id;
const node=await mqtt.connectAsync('mqtt://127.0.0.1:1883',{protocolVersion:5,clean:true,reconnectPeriod:0,connectTimeout:5000});
const browser=await chromium.launch({headless:true});
try {
 const page=await browser.newPage({viewport:{width:390,height:844},permissions:['clipboard-read','clipboard-write']});
 const errors=[];page.on('pageerror',e=>errors.push(e.name));
 await page.goto(process.env.SENTINEL_APP_URL??'http://127.0.0.1:5173');
 assert.equal(await page.getByRole('button',{name:'Conectar WS',exact:true}).count(),0);
 assert.equal(await page.locator('[name="endpoint"],[name="deviceId"]').count(),0);
 await page.evaluate(async deviceId=>{
  const {connectMqtt}=await import('/src/controller.ts');
  await connectMqtt({endpoint:'ws://127.0.0.1:9001/mqtt',deviceId});
 },lab.node_id);
 await page.getByText('Canal conectado',{exact:true}).waitFor();
 await node.publishAsync(`sentinel/v2/nodes/${lab.node_id}/state`,JSON.stringify(fixture),{qos:1,retain:false});
 await page.getByRole('heading',{name:lab.node_id,exact:true}).waitFor();
 for(const name of ['ca_certificate','username','password','mqtt_username','mqtt_password'])assert.equal(await page.locator(`[name="${name}"]`).count(),0);
 await page.getByRole('button',{name:'Cebo de Red Local',exact:true}).click();
 await page.getByRole('dialog').getByRole('button',{name:'Cancelar'}).click();
 await page.getByRole('heading',{name:'Servicios',exact:true}).waitFor();
 await page.getByRole('button',{name:'Copiar IP',exact:true}).click();
 await page.getByText('IP copiada.',{exact:true}).waitFor();
 assert.equal(await page.evaluate(()=>navigator.clipboard.readText()),fixture.payload.module.lan_ipv4);
 await page.getByRole('button',{name:'Copiar URL HTTP',exact:true}).click();
 await page.getByText('URL HTTP copiada.',{exact:true}).waitFor();
 assert.equal(await page.evaluate(()=>navigator.clipboard.readText()),`http://${fixture.payload.module.lan_ipv4}/`);
 assert.equal(await page.evaluate(()=>document.documentElement.scrollWidth<=innerWidth),true);
 assert.deepEqual(errors,[]);
 await page.getByRole('button',{name:'Desconectar sesión',exact:true}).click();
 await page.getByText('Sin conexión',{exact:true}).waitFor();
 await page.getByText('Conecta el nodo para consultar su IPv4.',{exact:true}).waitFor();
 assert.equal(await page.getByRole('button',{name:'Copiar IP',exact:true}).count(),0);
 assert.equal(await page.getByRole('button',{name:'Copiar URL HTTP',exact:true}).count(),0);
 console.log('PASS Chromium móvil: WS anónimo contra broker local, estado v2 TCP→WS, copia de IPv4/URL HTTP y retiro al desconectar.');
} catch (error) {
 console.error('FAIL browser MQTT:', error instanceof Error?error.message:'error desconocido');
 process.exitCode=1;
} finally {await browser.close();await node.endAsync(true);}
