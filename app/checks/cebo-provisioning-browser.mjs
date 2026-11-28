import assert from 'node:assert/strict';
import {chromium} from 'playwright';

const browser = await chromium.launch({headless: true});
try {
  const page = await browser.newPage({viewport: {width: 390, height: 720}, permissions: ['clipboard-read', 'clipboard-write']});
  await page.clock.install();
  page.setDefaultTimeout(10000);
  await page.goto(process.env.SENTINEL_APP_URL ?? 'http://127.0.0.1:5173');
  await page.getByText('Esta compilación usa un nodo simulado', {exact: false}).waitFor();
  await page.getByRole('button', {name: 'Buscar y conectar BLE'}).click();
  const profiles = page.locator('.profile-options');
  const activate = profiles.getByRole('button', {name: /^Cebo/});
  const modal = page.getByRole('dialog', {name: 'Conectividad del nodo'});
  const saved = 'Configuración Wi-Fi y MQTT guardada en el nodo.';
  const activeProfile = page.locator('.profile-display').getByRole('heading');
  const nav = page.getByRole('navigation', {name: 'Secciones de módulos'});
  const ceboTab = nav.getByRole('button', {name: 'Cebo de Red Local', exact: true});
  await page.getByText('Configuración Wi-Fi y MQTT pendiente de guardar.', {exact: true}).waitFor();
  const mqtt = await page.evaluateHandle(async () => {
    const {controller} = await import('/src/controller.ts');
    const ble = controller.ble;
    const send = ble.send.bind(ble);
    const observed = {available: false, rejectSave: false, configurations: [], retries: []};
    ble.node.mqttAvailable = () => observed.available;
    ble.send = message => {
      const {operation, args, command_id} = message.payload;
      if (operation === 'configure_connectivity') {
        observed.configurations.push(Object.hasOwn(args, 'mqtt_uri'));
        if (observed.rejectSave) {
          const current = ble.node.state();
          return controller.receive({
            ...current, type: 'ack', message_id: 'test-manual-persistence-error',
            payload: {command_id, revision: current.payload.revision, status: 'rejected', error: 'resource_error', result: null},
          }, 'ble');
        }
      }
      if (operation === 'cebo.retry_mqtt') observed.retries.push(Object.keys(args));
      return send(message);
    };
    return observed;
  });

  await activate.click();
  await modal.waitFor();
  assert.equal(await modal.evaluate(dialog => dialog.contains(document.activeElement)), true);
  await modal.getByLabel('Contraseña Wi-Fi').fill('fixture-only');
  await page.keyboard.press('Escape');
  await modal.waitFor({state: 'hidden'});
  assert.equal(await activate.evaluate(button => document.activeElement === button), true);
  assert.equal(await page.locator('[name="wifi_password"]').count(), 0);
  assert.equal(await activeProfile.innerText(), 'Reposo');

  await profiles.getByRole('button', {name: /^Sanitizador/}).click();
  await activeProfile.filter({hasText: 'Sanitizador'}).waitFor();
  const notify = await page.evaluateHandle(async () => {
    const {controller} = await import('/src/controller.ts');
    let previous;
    return async (source, retained, reuse = false) => {
      const message = reuse ? previous : controller.ble.node.stateMessage();
      message.payload.cebo_button = true;
      if (!retained && source === 'ble') previous = message;
      await controller.receive(message, source, retained);
    };
  });
  await page.evaluate(fn => fn('mqtt', true), notify);
  await page.evaluate(fn => fn('mqtt', false), notify);
  assert.equal(await modal.count(), 0);
  await page.evaluate(fn => fn('ble', false), notify);
  await modal.waitFor();
  assert.equal(await activeProfile.innerText(), 'Sanitizador');
  assert.equal(await modal.getByLabel('SSID de red autorizada').count(), 0);
  await modal.getByRole('button', {name: 'Cancelar'}).click();
  await page.evaluate(fn => fn('ble', false, true), notify);
  await page.getByRole('button', {name: 'Consultar estado'}).click();
  await page.waitForFunction(() => document.querySelector('[aria-busy="true"]') === null);
  assert.equal(await modal.count(), 0);

  await ceboTab.click();
  await modal.getByRole('button', {name: 'Pasar a Reposo'}).click();
  await modal.getByLabel('SSID de red autorizada').fill('Red ficticia');
  await modal.getByLabel('Contraseña Wi-Fi').fill('fixture-only');
  assert.equal(await modal.getByLabel('Conexión al broker MQTT').inputValue(), 'automatic');
  assert.equal(await modal.getByLabel('URI MQTT del nodo').count(), 0);
  const save = modal.getByRole('button', {name: 'Guardar configuración por BLE'});
  await save.click();
  assert.equal(await save.getAttribute('aria-busy'), 'true');
  assert.equal(await modal.getByLabel('Contraseña Wi-Fi').inputValue(), '');
  await modal.getByText(saved, {exact: true}).waitFor();
  const proceed = modal.getByRole('button', {name: 'Continuar a Cebo'});
  await proceed.click();
  await modal.waitFor({state: 'hidden'});
  await page.getByRole('button', {name: 'Iniciar Cebo'}).waitFor();
  await page.getByRole('progressbar', {name: 'Conexión MQTT en curso'}).waitFor();
  const setBroker = await page.evaluateHandle(async () => {
    const {controller} = await import('/src/controller.ts');
    return async (status, error = null) => {
      const node = controller.ble.node;
      node.setLinks({ble: 'connected', wifi: 'connected', mqtt: status});
      const message = node.stateMessage();
      message.payload.error = error;
      await controller.receive(message, 'ble');
    };
  });
  await page.evaluate(fn => fn('connecting'), setBroker);
  await page.clock.runFor(16000);
  await page.getByRole('status').filter({hasText: 'El intento está tardando más de lo habitual y sigue en curso.'}).waitFor();
  assert.equal(await page.getByText('No se pudo conectar al broker automáticamente.', {exact: false}).count(), 0);
  await page.evaluate(fn => fn('error', 'resource_error'), setBroker);
  const failure = page.getByText('No se pudo conectar al broker automáticamente. El nodo volverá a intentarlo.', {exact: true});
  await failure.waitFor();
  await page.getByText('Diagnóstico del nodo: resource_error', {exact: true}).waitFor();
  await page.evaluate(fn => fn('connecting', 'resource_error'), setBroker);
  await page.getByText('Buscando el broker MQTT en la red local…', {exact: false}).waitFor();
  assert.equal(await failure.count(), 0);
  await page.getByText('Diagnóstico del nodo: resource_error', {exact: true}).waitFor();
  await page.evaluate(fn => fn('error'), setBroker);
  await failure.waitFor();
  const fallback = page.getByRole('button', {name: 'Introducir URI MQTT manual'});
  await fallback.click();
  await modal.getByRole('button', {name: 'Pasar a Reposo'}).waitFor();
  await modal.getByRole('button', {name: 'Cancelar'}).click();
  await page.evaluate(observed => { observed.available = true; }, mqtt);
  await page.evaluate(async () => {
    const {nodeStore} = await import('/src/store.ts');
    nodeStore.getState().setError('Error independiente');
  });
  await page.getByRole('button', {name: 'Reintentar búsqueda MQTT'}).click();
  await page.getByText('Solicitando un nuevo intento de conexión MQTT…', {exact: false}).waitFor();
  await page.getByRole('progressbar', {name: 'Conexión MQTT en curso'}).waitFor();
  await page.getByText('Broker MQTT conectado.', {exact: true}).waitFor();
  assert.equal(await failure.count(), 0);
  assert.equal(await page.getByRole('progressbar', {name: 'Conexión MQTT en curso'}).count(), 0);
  await page.getByRole('alert').filter({hasText: 'Error independiente'}).waitFor();
  await page.evaluate(fn => fn('connected', 'resource_error'), setBroker);
  await page.getByText('Diagnóstico del nodo: resource_error', {exact: true}).waitFor();
  await page.getByText('Broker MQTT conectado.', {exact: true}).waitFor();
  await page.evaluate(fn => fn('connected'), setBroker);
  await page.getByText('Diagnóstico del nodo: resource_error', {exact: true}).waitFor({state: 'hidden'});
  await page.getByText('Este firmware no informa la IPv4 del ESP32.', {exact: true}).waitFor();
  const setLan = await page.evaluateHandle(async () => {
    const {controller} = await import('/src/controller.ts');
    return async (wifi, lan_ipv4, http) => {
      const message = controller.ble.node.stateMessage();
      message.payload.transport.wifi = wifi;
      message.payload.module.lan_ipv4 = lan_ipv4;
      message.payload.module.http.status = http;
      await controller.receive(message, 'ble');
    };
  });
  const copyIp = page.getByRole('button', {name: 'Copiar IP', exact: true});
  const copyUrl = page.getByRole('button', {name: 'Copiar URL HTTP', exact: true});
  await page.evaluate(fn => fn('connecting', null, 'stopped'), setLan);
  await page.getByText('Esperando una dirección IPv4 por DHCP.', {exact: true}).waitFor();
  assert.equal(await copyIp.count(), 0);
  await page.evaluate(fn => fn('connected', '192.0.2.24', 'stopped'), setLan);
  await copyIp.click();
  await page.getByText('IP copiada.', {exact: true}).waitFor();
  assert.equal(await page.evaluate(() => navigator.clipboard.readText()), '192.0.2.24');
  assert.equal(await copyUrl.count(), 0);
  await page.evaluate(fn => fn('connected', '192.0.2.25', 'running'), setLan);
  await copyUrl.click();
  await page.getByText('URL HTTP copiada.', {exact: true}).waitFor();
  assert.equal(await page.evaluate(() => navigator.clipboard.readText()), 'http://192.0.2.25/');
  await page.evaluate(async () => {
    const {controller} = await import('/src/controller.ts');
    controller.ble.startPolling(async () => {});
  });
  await page.clock.runFor(16000);
  await page.getByText('Estado antiguo. Consulta de nuevo la IPv4 del ESP32.', {exact: true}).waitFor();
  assert.equal(await copyIp.count(), 0);
  assert.equal(await copyUrl.count(), 0);
  await page.evaluate(fn => fn('disconnected', null, 'stopped'), setLan);
  await page.getByText('Wi-Fi del ESP32 desconectada.', {exact: true}).waitFor();
  assert.equal(await copyIp.count(), 0);
  await page.evaluate(fn => fn('connected'), setBroker);
  assert.deepEqual(await mqtt.jsonValue(), {available: true, rejectSave: false, configurations: [false], retries: [[]]});
  assert.equal(await page.getByRole('heading', {name: 'Perfiles de recursos'}).count(), 0);
  assert.equal(await page.getByRole('heading', {name: 'Actividad', exact: true}).count(), 0);
  assert.equal(await page.getByRole('heading', {name: 'Intentos de acceso', exact: true}).count(), 0);

  await page.getByRole('button', {name: 'Cerrar error'}).click();
  await page.evaluate(async () => {
    const {nodeStore} = await import('/src/store.ts');
    nodeStore.getState().setBleNotification('invalid');
  });
  const bluetoothNotice = page.getByRole('status').filter({hasText: 'Se descartó una notificación Bluetooth inválida.'});
  await bluetoothNotice.waitFor();
  assert.equal(await page.getByRole('alert').count(), 0);
  assert.equal(await page.getByText('Canal conectado', {exact: true}).count(), 1);
  await page.evaluate(async () => {
    const {nodeStore} = await import('/src/store.ts');
    nodeStore.getState().setBleNotification(null);
  });
  await bluetoothNotice.waitFor({state: 'hidden'});

  await page.evaluate(fn => fn('ble', false), notify);
  await modal.getByText(saved, {exact: true}).waitFor();
  assert.equal(await modal.getByLabel('Contraseña Wi-Fi').count(), 0);
  await proceed.click();
  await modal.waitFor({state: 'hidden'});
  const stats = page.getByRole('button', {name: 'Consultar estadísticas'});
  await stats.click();
  assert.equal(await stats.getAttribute('aria-busy'), 'true');
  assert.equal(await page.getByRole('button', {name: 'Iniciar Cebo'}).getAttribute('aria-busy'), 'false');
  await page.getByRole('status').filter({hasText: /Orden .*Aplicada/}).waitFor();
  await page.waitForFunction(() => document.querySelector('[aria-busy="true"]') === null);
  await page.evaluate(async () => {
    const {controller} = await import('/src/controller.ts');
    const old = controller.ble.node.state();
    old.payload.cebo_button = true;
    const queued = controller.receive(old, 'ble');
    await controller.ble.disconnect();
    await queued;
    await controller.connectBle();
  });
  await page.getByRole('button', {name: 'Consultar estadísticas'}).waitFor();
  assert.equal(await modal.count(), 0);

  // Replace a saved destination while Cebo owns an active MQTT session.
  await ceboTab.click();
  await modal.getByRole('button', {name: 'Cambiar configuración'}).click();
  await modal.getByRole('button', {name: 'Pasar a Reposo'}).click();
  await modal.getByLabel('Conexión al broker MQTT').selectOption('manual');
  await modal.getByLabel('URI MQTT del nodo').waitFor();
  assert.equal(await modal.getByLabel('URI MQTT del nodo').inputValue(), '');
  assert.equal(await modal.getByLabel('Contraseña Wi-Fi').inputValue(), '');
  await modal.getByText(saved, {exact: true}).waitFor();
  await modal.getByLabel('SSID de red autorizada').fill('Otra red ficticia');
  await modal.getByLabel('Contraseña Wi-Fi').fill('fixture-only');
  await modal.getByLabel('URI MQTT del nodo').fill('mqtt://broker.example.invalid:1883');
  await page.evaluate(observed => { observed.rejectSave = true; }, mqtt);
  await save.click();
  await modal.getByRole('alert').filter({hasText: 'resource_error'}).waitFor();
  await modal.getByText('Búsqueda automática del broker guardada.', {exact: true}).waitFor();
  assert.equal(await modal.getByLabel('Contraseña Wi-Fi').inputValue(), '');
  assert.equal(await modal.getByLabel('URI MQTT del nodo').inputValue(), '');
  await page.evaluate(observed => { observed.rejectSave = false; }, mqtt);
  await modal.getByLabel('Contraseña Wi-Fi').fill('fixture-only');
  await modal.getByLabel('URI MQTT del nodo').fill('mqtt://broker.example.invalid:1883');
  await save.click();
  await modal.getByText('Broker manual guardado.', {exact: true}).waitFor();
  await proceed.click();
  await page.getByText('Broker MQTT conectado.', {exact: true}).waitFor();
  await page.evaluate(fn => fn('error'), setBroker);
  await page.getByText('No se pudo conectar al broker MQTT.', {exact: true}).waitFor();
  await page.getByRole('button', {name: 'Reintentar conexión MQTT'}).waitFor();
  assert.equal(await failure.count(), 0);
  assert.deepEqual(await mqtt.jsonValue(), {available: true, rejectSave: false, configurations: [false, true, true], retries: [[]]});
  assert.equal(await page.getByText('fixture-only', {exact: false}).count(), 0);
  assert.equal(await page.getByText('mqtt://broker.example.invalid', {exact: false}).count(), 0);
  console.log('PASS Cebo simulado: foco, aviso físico, búsqueda, error, reintento BLE, estadísticas y reprovisionamiento manual.');
} finally {
  await browser.close();
}
