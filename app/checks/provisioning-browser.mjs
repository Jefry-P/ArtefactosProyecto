import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {chromium} from 'playwright';

const fixture = JSON.parse(readFileSync(new URL('../../contracts/fixtures/v2/states/idle.valid.json', import.meta.url)));
const typedUri = 'mqtt://192.0.2.40:1884';
const browser = await chromium.launch({headless: true});
try {
  const page = await browser.newPage();
  await page.clock.install();
  await page.goto(process.env.SENTINEL_APP_URL ?? 'http://127.0.0.1:5173');
  await page.evaluate(async state => {
    const {nodeStore} = await import('/src/store.ts');
    const {controller} = await import('/src/controller.ts');
    const store = nodeStore.getState();
    store.select(state.device_id);
    store.setLink('ble', 'connected');
    store.receive(state, 'ble', false, performance.now());
    controller.ble.readMetadata = async () => nodeStore.getState().metadata;
  }, fixture);
  const opener = page.getByRole('button', {name: 'Configurar conectividad'});
  await opener.click();
  const modal = page.getByRole('dialog', {name: 'Conectividad del nodo'});
  const uri = modal.getByLabel('URI MQTT del nodo');
  const password = modal.getByLabel('Contraseña Wi-Fi');
  const submit = modal.getByRole('button', {name: 'Guardar configuración por BLE'});
  const observed = await page.evaluateHandle(async () => {
    const {controller} = await import('/src/controller.ts');
    const {nodeStore} = await import('/src/store.ts');
    const uri = document.querySelector('input[name="mqtt_uri"]');
    const password = uri.form.elements.namedItem('wifi_password');
    const observed = {requests: [], blockedByMissingUri: 0, reject: false};
    uri.addEventListener('invalid', () => {
      if (uri.validity.valueMissing) observed.blockedByMissingUri++;
    });
    // Exercise the real form and controller with only the BLE adapter replaced.
    controller.ble.send = async message => {
      const {payload} = message;
      observed.requests.push({operation: payload.operation, uri: payload.args.mqtt_uri, passwordCleared: password.value === ''});
      if (!observed.reject) return;
      const state = nodeStore.getState();
      await controller.receive({
        ...state.snapshot, type: 'ack', message_id: 'test-provisioning-rejection',
        payload: {command_id: payload.command_id, revision: state.snapshot.payload.revision,
          status: 'rejected', error: 'resource_error', result: null},
      }, 'ble');
    };
    return observed;
  });

  await modal.getByLabel('SSID de red autorizada').fill('Red de prueba');
  await password.fill('fixture-only');
  await submit.click();
  assert.equal((await observed.jsonValue()).blockedByMissingUri, 1);
  await page.evaluate(result => { result.reject = true; }, observed);
  await uri.fill(typedUri);
  await submit.click();
  await modal.getByRole('alert').filter({hasText: 'resource_error'}).waitFor();
  assert.equal(await password.inputValue(), '');
  assert.equal(await uri.inputValue(), '');
  assert.equal(await submit.getAttribute('aria-busy'), 'false');
  assert.deepEqual((await observed.jsonValue()).requests, [
    {operation: 'configure_connectivity', uri: typedUri, passwordCleared: true},
  ]);
  assert.equal(await page.getByText(typedUri, {exact: false}).count(), 0);

  await page.evaluate(result => { result.reject = false; }, observed);
  await password.fill('fixture-only');
  await uri.fill(typedUri);
  await submit.click();
  assert.equal(await submit.getAttribute('aria-busy'), 'true');
  await page.keyboard.press('Escape');
  await modal.waitFor({state: 'hidden'});
  assert.equal(await opener.evaluate(button => button === document.activeElement), true);
  await opener.click();
  assert.equal(await password.inputValue(), '');
  assert.equal(await uri.inputValue(), '');
  assert.equal(await submit.getAttribute('aria-busy'), 'false');
  await modal.getByLabel('SSID de red autorizada').fill('Red de prueba');
  await uri.fill(typedUri);
  await uri.press('Enter');
  await page.clock.fastForward(12001);
  await modal.getByRole('alert').filter({hasText: 'no confirmó la orden a tiempo'}).waitFor();
  assert.equal(await submit.getAttribute('aria-busy'), 'false');
  console.log('PASS formulario BLE: URI exacta, validación, rechazo local saneado y descarte de secretos al cerrar.');
} finally {
  await browser.close();
}
