// Run against the local Vite server. BLE and journal delays are test fixtures.
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {after, before, test} from 'node:test';
import {join} from 'node:path';
import {chromium} from 'playwright';

const url = process.env.SENTINEL_APP_URL ?? 'http://127.0.0.1:5173';
const screenshotDir = process.env.SENTINEL_VISUAL_SCREENSHOTS;
const fixture = path => JSON.parse(readFileSync(new URL(`../../contracts/fixtures/v2/${path}.valid.json`, import.meta.url)));
let browser;
before(async () => { browser = await chromium.launch(); });
after(async () => { await browser?.close(); });

async function openApp(t, options) {
  const page = await browser.newPage(options);
  page.setDefaultTimeout(8000);
  const errors = [];
  const external = [];
  page.on('pageerror', error => errors.push(error.message));
  await page.route('**/*', async route => {
    if (new URL(route.request().url()).origin === new URL(url).origin) return route.continue();
    external.push(route.request().url());
    return route.abort();
  });
  t.after(async () => {
    await page.close();
    assert.deepEqual(errors, []);
    assert.deepEqual(external, []);
  });
  await page.goto(url);
  await page.getByRole('heading', {name: 'Estado del nodo', exact: true}).waitFor();
  return page;
}

const nav = page => page.getByRole('navigation', {name: 'Secciones de módulos'});
const button = (page, name) => page.getByRole('button', {name, exact: true});
const busyButtons = page => page.locator('button[aria-busy="true"]');
const fitsViewport = page => page.evaluate(() => document.documentElement.scrollWidth === window.innerWidth);
const capture = async (page, name) => {
  if (screenshotDir) await page.screenshot({path: join(screenshotDir, `sentinel-${name}.png`)});
};

function luminance(rgb) {
  const channels = rgb.match(/[\d.]+/g).slice(0, 3).map(value => {
    const s = Number(value) / 255;
    return s <= .04045 ? s / 12.92 : ((s + .055) / 1.055) ** 2.4;
  });
  return channels[0] * .2126 + channels[1] * .7152 + channels[2] * .0722;
}

async function checkContrast(element, surface, minimum = 4.5, color = 'color', pseudo = null) {
  const [fg, bg] = await Promise.all([
    element.evaluate((node, [property, pseudo]) => getComputedStyle(node, pseudo)[property], [color, pseudo]),
    surface.evaluate(node => getComputedStyle(node).backgroundColor),
  ]);
  const [light, dark] = [luminance(fg), luminance(bg)].sort((a, b) => b - a);
  const ratio = (light + .05) / (dark + .05);
  assert.ok(ratio >= minimum, `${fg} sobre ${bg}: ${ratio.toFixed(2)}:1 (mínimo ${minimum}:1)`);
  return ratio.toFixed(2);
}

test('General conserva jerarquía, contraste y flujo a 320, 390 y 1440 px', async t => {
  const page = await openApp(t, {viewport: {width: 320, height: 780}, isMobile: true, hasTouch: true});
  const desktop = await openApp(t, {viewport: {width: 1440, height: 1000}});
  for (const [screen, width] of [[page, 320], [page, 390], [desktop, 1440]]) {
    await screen.setViewportSize({width, height: width < 600 ? 844 : 1000});
    const selected = nav(screen).getByRole('button', {name: 'General', pressed: true});
    const unavailable = nav(screen).getByRole('button', {name: /Auditor y Sanitizador/});
    const primary = button(screen, 'Buscar y conectar BLE');
    const card = screen.locator('.connection-grid .card').first();
    assert.ok(await selected.isVisible());
    assert.ok(await unavailable.isDisabled());
    assert.ok((await primary.boundingBox()).height >= 44);
    assert.ok(await fitsViewport(screen));
    assert.equal(await screen.locator('header.topbar').evaluate(el => getComputedStyle(el).position), 'static');
    assert.equal(await nav(screen).evaluate(el => getComputedStyle(el).position), 'static');
    assert.match(await screen.locator('html').evaluate(el => getComputedStyle(el).fontFamily), /^system-ui/);
    assert.equal(await screen.evaluate(() => performance.getEntriesByType('resource').some(entry => /\.(woff2?|ttf)(\?|$)/.test(entry.name))), false);

    await screen.locator('.brand').focus();
    await screen.keyboard.press('Tab');
    assert.ok(await selected.evaluate(el => document.activeElement === el && el.matches(':focus-visible')));
    assert.ok(await selected.evaluate(el => parseFloat(getComputedStyle(el).outlineWidth) >= 2));
    const ratios = [
      await checkContrast(selected, selected),
      await checkContrast(unavailable, unavailable),
      await checkContrast(primary, primary),
      await checkContrast(card.locator('.eyebrow'), card),
      await checkContrast(selected, nav(screen), 3, 'outlineColor'),
    ];
    t.diagnostic(`${width} px · selección, desactivado, acción, rótulo y foco: ${ratios.join(', ')}`);
    await screen.evaluate(() => window.scrollTo(0, document.body.scrollHeight));
    assert.ok(await screen.locator('header.topbar').evaluate(el => el.getBoundingClientRect().bottom < 0));
    await screen.evaluate(() => {
      document.activeElement.blur();
      window.scrollTo(0, 0);
    });
    await capture(screen, `general-${width}`);
  }
});

async function seed(page, profile) {
  await page.evaluate(async state => {
    const {controller} = await import('/src/controller.ts');
    const store = controller.store.getState();
    store.select(state.device_id);
    store.setLink('ble', 'connected');
    store.receive(state, 'ble', false, performance.now());
  }, fixture(`states/${profile}`));
}

test('Sanitizador espera el ACK local, vuelve tras un fallo y respeta movimiento reducido', async t => {
  const page = await openApp(t, {viewport: {width: 390, height: 844}, isMobile: true, hasTouch: true});
  await seed(page, 'sanitizador');
  await page.evaluate(async () => {
    const {controller} = await import('/src/controller.ts');
    const state = controller.store.getState();
    const snapshot = state.snapshot;
    state.receive({...snapshot, seq: 2, payload: {...snapshot.payload,
      capabilities: {...snapshot.payload.capabilities, sanitizador: true},
      module: {...snapshot.payload.module, upstream: 'connected'},
    }}, 'ble', false, performance.now());
    controller.ble.readMetadata = async () => controller.store.getState().metadata;
    controller.ble.send = async message => { window.command = message; };
  });
  await nav(page).getByRole('button', {name: 'Auditor y Sanitizador', exact: true}).click();
  const domain = page.getByPlaceholder('tracker.example', {exact: true});
  t.diagnostic(`Ejemplo de campo: ${await checkContrast(domain, domain, 4.5, 'color', '::placeholder')}:1`);
  const update = button(page, 'Actualizar lista');
  await update.click();
  await busyButtons(page).and(update).waitFor();
  await page.waitForFunction(async () => {
    const {controller} = await import('/src/controller.ts');
    return controller.store.getState().commands.some(item => item.id === window.command?.payload.command_id && item.status === 'pending');
  });
  assert.equal(await busyButtons(page).count(), 1);
  assert.ok(await update.isDisabled());
  assert.equal(await update.evaluate(el => getComputedStyle(el, '::after').animationName), 'action-spin');
  await page.emulateMedia({reducedMotion: 'reduce'});
  assert.deepEqual(await update.evaluate(el => {
    const ring = getComputedStyle(el, '::after');
    return [ring.animationName, ring.content, ring.borderTopWidth, getComputedStyle(el).transitionDuration];
  }), ['none', '""', '2px', '0s']);
  assert.ok(await fitsViewport(page));
  await capture(page, 'sanitizador-390-espera');

  await page.evaluate(async response => {
    const {controller} = await import('/src/controller.ts');
    response.payload.command_id = window.command.payload.command_id;
    await controller.receive(response, 'ble');
  }, fixture('acks/sanitizador.clients'));
  await page.getByRole('cell', {name: '192.0.2.2'}).waitFor();
  await busyButtons(page).waitFor({state: 'detached'});
  assert.ok(await update.isEnabled());

  await page.evaluate(async () => {
    const {controller} = await import('/src/controller.ts');
    controller.ble.readMetadata = async () => { throw new Error('Fallo BLE de prueba'); };
  });
  await update.click();
  await page.getByRole('alert').filter({hasText: 'Fallo BLE de prueba'}).waitFor();
  await busyButtons(page).waitFor({state: 'detached'});
  assert.ok(await update.isEnabled());

  const setAuditStatus = status => page.evaluate(async status => {
    const {controller} = await import('/src/controller.ts');
    const state = controller.store.getState();
    const snapshot = state.snapshot;
    state.receive({...snapshot, seq: snapshot.seq + 1, payload: {...snapshot.payload,
      revision: snapshot.payload.revision + 1,
      module: {...snapshot.payload.module, audit_status: status},
    }}, 'ble', false, performance.now());
  }, status);
  await setAuditStatus('running');
  const audit = button(page, 'Ejecutar auditoría');
  await busyButtons(page).and(audit).waitFor();
  assert.ok(await audit.isDisabled());
  await setAuditStatus('complete');
  await busyButtons(page).waitFor({state: 'detached'});
  assert.ok(await audit.isEnabled());
});

test('El guardado del historial USB muestra actividad en su propio botón', async t => {
  const page = await openApp(t, {viewport: {width: 390, height: 844}});
  await seed(page, 'escudo');
  await nav(page).getByRole('button', {name: 'Escudo Pasivo', exact: true}).click();
  await page.evaluate(async () => {
    const {controller} = await import('/src/controller.ts');
    controller.store.getState().setLink('ble', 'disconnected');
    controller.restartHistoryAfterUsb = () => new Promise(resolve => { window.finishArchive = resolve; });
  });
  await page.getByText('Después de reinstalar el firmware por USB', {exact: true}).click();
  await page.getByRole('checkbox', {name: /Confirmo que reinstalé/}).check();
  const save = button(page, 'Guardar historial anterior e iniciar uno nuevo');
  await save.click();
  await busyButtons(page).and(save).waitFor();
  assert.equal(await busyButtons(page).count(), 1);
  assert.ok(await save.isDisabled());
  await page.evaluate(() => window.finishArchive());
  await busyButtons(page).waitFor({state: 'detached'});
  assert.equal(await page.getByRole('checkbox', {name: /Confirmo que reinstalé/}).isChecked(), false);
});
