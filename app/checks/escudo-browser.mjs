// Contract-driven browser check. The BLE boundary is simulated only in this runner.
import {chromium} from 'playwright';
import {readFileSync} from 'node:fs';
import assert from 'node:assert/strict';
const fixture=path=>JSON.parse(readFileSync(new URL(`../../contracts/fixtures/v2/${path}.valid.json`,import.meta.url)));
const browser=await chromium.launch({headless:true});
try{
 const page=await browser.newPage({viewport:{width:390,height:844}}),failures=[];
 page.on('pageerror',e=>failures.push(e.message));
 await page.goto(process.env.SENTINEL_APP_URL??'http://127.0.0.1:5184');
 await page.getByRole('heading',{name:'Estado del nodo'}).waitFor();
 assert.equal(await page.getByRole('region',{name:'Diagnóstico P1 BLE'}).count(),0);
 await page.evaluate(async({state,catalog})=>{
  const {nodeStore}=await import('/src/store.ts'),{controller}=await import('/src/controller.ts');
  state.payload.capabilities.capture=true;state.payload.capabilities.detectors=true;state.payload.module.target=null;state.payload.module.scan_status='idle';state.payload.module.scan_id=null;
  nodeStore.getState().select(state.device_id);nodeStore.getState().setLink('ble','connected');
  nodeStore.getState().receive(structuredClone(state),'ble',false,performance.now());
  const meta={version:2,device_id:state.device_id,boot_id:state.boot_id,revision:state.payload.revision,uptime_ms:1000,max_message_bytes:2048};
  controller.ble.readMetadata=async()=>meta;window.escudoSent=[];window.rejectSelection=false;
  window.publishEscudo=async updates=>{
   Object.assign(state.payload.module,updates);
   state.payload.revision=++meta.revision;state.uptime_ms=++meta.uptime_ms;
   await controller.receive(state,'ble');
  };
  controller.ble.send=async command=>{
   window.escudoSent.push(structuredClone(command));meta.uptime_ms+=100;let result=null,error=null;
   const op=command.payload.operation,args=command.payload.args;
   if(op==='escudo.scan')result={kind:'job',job_id:command.payload.command_id};
   if(op==='escudo.networks'){
    result=structuredClone(catalog.payload.result);
    result.scan_id=state.payload.module.scan_id;
    if(args.after===null){result.networks[0].ssid='';result.more=true;result.next='next-page';}
    else{result.networks[0].ssid={encoding:'hex',value:'ff'};result.networks[0].bssid='02:00:00:00:00:02';}
   }
   if(op==='escudo.select_target'){
    if(window.rejectSelection)error='busy';
    else {state.payload.module.target=args;result={kind:'escudo.target',target:{...args,capture_status:'stopped'}};meta.revision++;}
   }
   if(op==='escudo.capture_start'){state.payload.module.capture_status='running';meta.revision++;}
   if(op==='escudo.capture_stop'){state.payload.module.capture_status='stopped';meta.revision++;}
   state.payload.revision=meta.revision;state.uptime_ms=meta.uptime_ms;
   if(op==='get_state')result={kind:'state',state:structuredClone(state.payload)};
   const ack={...catalog,message_id:'ack-'+window.escudoSent.length,uptime_ms:meta.uptime_ms,seq:window.escudoSent.length,payload:{command_id:command.payload.command_id,status:error?'rejected':'applied',revision:meta.revision,error,result}};
   if(op==='escudo.scan'){window.finishScanAck=()=>controller.receive(ack,'ble');return;}
   if(op==='escudo.networks'&&args.after===null){window.finishCatalog=()=>controller.receive(ack,'ble');return;}
   if(op==='escudo.select_target'&&window.holdSelection&&!error){window.finishSelection=()=>controller.receive(ack,'ble');return;}
   await controller.receive(ack,'ble');
  };
 },{state:fixture('states/escudo'),catalog:fixture('acks/escudo.networks')});
 await page.getByRole('navigation',{name:'Secciones de módulos'}).getByRole('button',{name:'Escudo Pasivo',exact:true}).click();
 const panel=page.getByRole('region',{name:'Escudo Pasivo',exact:true});
 const monitoringSections=['Actividad de radio','Volumen de alertas','Cobertura y recuperación','Incidentes e indicios']
  .map(name=>panel.getByRole('heading',{name,exact:true}));
 for(const heading of monitoringSections)assert.equal(await heading.count(),0);
 assert.equal(await panel.getByRole('button',{name:'Iniciar monitoreo',exact:true}).isDisabled(),true);
 const scan=panel.getByRole('button',{name:'Escanear redes',exact:true});
 await scan.click();
 assert.equal(await scan.getAttribute('aria-busy'),'true');
 await page.waitForFunction(()=>window.finishScanAck);
 await page.evaluate(()=>window.finishScanAck());
 await page.evaluate(()=>window.publishEscudo({scan_status:'idle'}));
 assert.equal(await scan.getAttribute('aria-busy'),'true');
 assert.equal(await scan.isDisabled(),true);
 const scanId=await page.evaluate(()=>window.escudoSent.find(m=>m.payload.operation==='escudo.scan').payload.command_id);
 await page.evaluate(scan_id=>window.publishEscudo({scan_status:'running',scan_id}),scanId);
 assert.equal(await scan.getAttribute('aria-busy'),'true');
 await page.evaluate(()=>window.publishEscudo({scan_status:'complete'}));
 await page.waitForFunction(()=>window.finishCatalog);
 assert.equal(await scan.getAttribute('aria-busy'),'true');
 await page.evaluate(()=>window.finishCatalog());
 await panel.getByRole('heading',{name:'SSID oculto'}).waitFor();
 assert.equal(await scan.getAttribute('aria-busy'),'false');
 assert.equal(await panel.getByRole('button',{name:'Ver redes detectadas'}).count(),0);
 await panel.getByRole('button',{name:'Cargar más redes'}).click();
 await panel.getByRole('heading',{name:'SSID hexadecimal: ff'}).waitFor();
 await page.evaluate(()=>{window.rejectSelection=true;});
 await panel.getByRole('button',{name:'Seleccionar 02:00:00:00:00:02'}).click();
 await panel.getByText(/Rechazada por el nodo/).waitFor();
 assert.equal(await panel.getByRole('button',{name:'Iniciar monitoreo',exact:true}).isDisabled(),true);
 const targetCard=panel.getByRole('article',{name:'Red SSID hexadecimal: ff · 02:00:00:00:00:02'});
 await targetCard.getByText(/La ESP32 rechazó esta selección/).waitFor();
 assert.equal(await targetCard.getByText('✓ Seleccionada',{exact:true}).count(),0);
 await page.evaluate(()=>{window.rejectSelection=false;window.holdSelection=true;});
 await panel.getByRole('button',{name:'Seleccionar 02:00:00:00:00:02'}).click();
 await targetCard.getByText(/Seleccionando red… Esperando confirmación/).waitFor();
 assert.equal(await targetCard.getByText('✓ Seleccionada',{exact:true}).count(),0);
 assert.equal(await panel.getByRole('button',{name:'Iniciar monitoreo',exact:true}).isDisabled(),true);
 await page.evaluate(async()=>{window.holdSelection=false;await window.finishSelection();});
 await targetCard.getByText('✓ Seleccionada',{exact:true}).waitFor();
 await targetCard.getByText(/Siguiente paso: iniciar monitoreo/).waitFor();
 await page.evaluate(async()=>{
  const {nodeStore}=await import('/src/store.ts');
  nodeStore.getState().setLink('ble','disconnected');
 });
 await targetCard.getByText('Selección anterior',{exact:true}).waitFor();
 await page.evaluate(async()=>{
  const {nodeStore}=await import('/src/store.ts');
  nodeStore.getState().setLink('ble','connected');
  await window.publishEscudo({});
 });
 await targetCard.getByText('✓ Seleccionada',{exact:true}).waitFor();
 assert.equal(await page.evaluate(()=>window.escudoSent.filter(m=>m.payload.operation==='escudo.networks').length),2);
 await page.screenshot({path:'/tmp/escudo-selection-mobile.png',fullPage:true});
 await targetCard.getByRole('button',{name:'Iniciar monitoreo de esta red',exact:true}).click();
 await panel.getByText('En ejecución',{exact:true}).waitFor();
 await targetCard.getByText(/Monitoreo activo en esta red/).waitFor();
 await page.evaluate(async({metric,events})=>{const {controller}=await import('/src/controller.ts');metric.uptime_ms=5000;await controller.receive(metric,'ble');for(const [i,e]of events.entries()){e.payload.journal_seq=i+1;await controller.receive(e,'ble');await controller.receive(e,'ble');}},{metric:fixture('metrics/escudo'),events:['deauth_burst','suspicious_disconnect','evil_twin','karma_indication','same-ssid-benign'].map(n=>fixture('events/escudo.'+n))});
 await panel.getByRole('img',{name:/Tramas acumuladas/}).waitFor();
 assert.equal(await panel.locator('tbody tr').count(),4);
 await page.evaluate(()=>window.publishEscudo({capture_status:'paused'}));
 await panel.getByText('En pausa',{exact:true}).waitFor();
 for(const heading of monitoringSections)await heading.waitFor();
 await page.evaluate(()=>window.publishEscudo({capture_status:'running'}));
 await panel.locator('tbody summary').first().click();
 for(const width of [390,1280]){await page.setViewportSize({width,height:844});assert.equal(await page.evaluate(()=>document.documentElement.scrollWidth<=innerWidth),true);}
 await panel.getByRole('button',{name:'Detener monitoreo'}).click();
 await panel.getByText('Detenida',{exact:true}).waitFor();
 for(const heading of monitoringSections)await heading.waitFor({state:'detached'});
 await page.evaluate(async()=>{const {nodeStore}=await import('/src/store.ts');nodeStore.getState().setLink('ble','disconnected');});
 assert.equal(await panel.getByRole('button',{name:'Escanear redes',exact:true}).isDisabled(),true);
 assert.equal(await panel.locator('tbody tr').count(),0);
 await page.setViewportSize({width:390,height:844});await page.screenshot({path:'/tmp/sentinel-escudo-mobile.png',fullPage:true});
 assert.deepEqual(failures,[]);
 console.log('PASS Escudo: stable scan loader, automatic catalog and pagination, hidden/hex SSID, selection, capture and pause, metrics and detectors, mobile/desktop width. Simulated BLE.');
}finally{await browser.close();}
