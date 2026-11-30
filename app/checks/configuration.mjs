// Browser checks with the simulated BLE node; no hardware evidence.
import {chromium} from 'playwright';
import assert from 'node:assert/strict';
const browser=await chromium.launch({headless:true,...(process.env.CHROMIUM_PATH?{executablePath:process.env.CHROMIUM_PATH}:{})});
try{
 const page=await browser.newPage({viewport:{width:390,height:844}});
 const errors=[];page.on('pageerror',e=>errors.push(e.message));
 await page.goto(process.env.SENTINEL_APP_URL??'http://127.0.0.1:5173');
 await page.getByRole('button',{name:'Buscar y conectar BLE'}).click();
 await page.getByRole('button',{name:/^Sanitizador Auditoría/}).click();
 await page.getByRole('navigation').getByRole('button',{name:'Auditor y Sanitizador',exact:true}).click();
 const ap=page.locator('section').filter({has:page.getByRole('heading',{name:'Punto de acceso de Sentinel',exact:true})});
 await ap.getByLabel('Nombre de la red (SSID)',{exact:true}).fill('Test');
 await ap.getByLabel('Contraseña del punto de acceso').fill('fictional-browser-key');
 await ap.getByLabel('IPv4 de la placa en esta red').fill('192.168.150.1');
 await ap.getByLabel('Máscara de red').fill('255.255.255.0');
 await ap.getByRole('button',{name:'Guardar punto de acceso'}).click();
 await ap.getByRole('status').filter({hasText:'El nodo confirmó'}).waitFor();
 assert.equal(await ap.getByLabel('Contraseña del punto de acceso').inputValue(),'');
 const leaked=await page.evaluate(async()=>{const {nodeStore}=await import('/src/store.ts');return JSON.stringify(nodeStore.getState());});
 assert.equal(leaked.includes('fictional-browser-key'),false);
 // A rejected dispatch must not leave the previous success banner visible.
 await ap.getByLabel('Contraseña del punto de acceso').fill('fictional-browser-key');
 await page.evaluate(async()=>{const {controller}=await import('/src/controller.ts');window.originalSend=controller.send.bind(controller);controller.send=async()=>{throw new Error('El nodo no confirmó la orden (subnet_conflict).');};});
 await ap.getByRole('button',{name:'Guardar punto de acceso'}).click();
 await ap.getByRole('alert').filter({hasText:'subnet_conflict'}).waitFor();
 assert.equal(await ap.getByRole('status').count(),0);
 await page.evaluate(async()=>{const {controller}=await import('/src/controller.ts');controller.send=window.originalSend;});
 const doh=page.locator('section').filter({has:page.getByRole('heading',{name:'DNS sobre HTTPS (DoH)',exact:true})});
 await doh.getByLabel('URL HTTPS del resolver').fill('https://resolver.example/dns-query');
 await doh.getByLabel('Certificado CA público (PEM)').fill('-----BEGIN CERTIFICATE-----\nRklDVElPTkFM\n-----END CERTIFICATE-----');
 await doh.getByRole('button',{name:'Guardar configuración DoH'}).click();
 await doh.getByRole('status').filter({hasText:'El nodo confirmó'}).waitFor();
 await page.screenshot({path:'/tmp/sentinel-configuration-mobile.png',fullPage:true});
 assert.equal(await page.evaluate(()=>document.documentElement.scrollWidth>innerWidth),false);
 await page.getByRole('navigation').getByRole('button',{name:'Cebo de Red Local',exact:true}).click();
 await page.getByRole('button',{name:'Cerrar aprovisionamiento'}).click();
 const mqtt=page.locator('section').filter({has:page.getByRole('heading',{name:'MQTT de la app',exact:true})});
 await mqtt.getByLabel('Dirección WebSocket del broker').fill('ws://192.0.2.1:9001/mqtt');
 await page.evaluate(async()=>{const {controller}=await import('/src/controller.ts');controller.connectMqtt=async()=>{throw new Error('Broker de prueba no disponible');};});
 await mqtt.getByRole('button',{name:'Conectar MQTT de la app',exact:true}).click();
 await mqtt.getByRole('alert').filter({hasText:'Broker de prueba no disponible'}).waitFor();
 assert.equal(await mqtt.getByRole('button',{name:'Conectar MQTT de la app',exact:true}).isEnabled(),true);
 assert.deepEqual(errors,[]);
 console.log('PASS: mobile AP/DoH confirmation, rejection, password cleanup, MQTT failure/retry, no overflow. Simulated only.');
}finally{await browser.close();}
