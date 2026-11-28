// Run against the app's local Vite server. All records and BLE replies are fixtures.
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {after, before, test} from 'node:test';
import {chromium} from 'playwright';

const fixture = path => JSON.parse(readFileSync(new URL(`../../contracts/fixtures/v2/${path}.valid.json`, import.meta.url)));
const rows = (count, makeRow) => Array.from({length: count}, (_, i) => makeRow(i + 1));
const event = (name, seq, details = {}) => {
  const value = fixture(`events/${name}`);
  return {...value, seq, uptime_ms: 1000 + seq, message_id: `${name}-${String(seq).padStart(3, '0')}`,
    payload: {...value.payload, journal_seq: seq, details: {...value.payload.details, ...details}}};
};
const appUrl = process.env.SENTINEL_APP_URL ?? 'http://127.0.0.1:5173';
let browser;
before(async () => { browser = await chromium.launch({headless: true}); });
after(async () => { await browser?.close(); });

async function screen(t) {
  const page = await browser.newPage({viewport: {width: 390, height: 844}});
  page.setDefaultTimeout(8000);
  const errors = [];
  page.on('pageerror', error => errors.push(error.message));
  t.after(async () => {
    await page.close();
    assert.deepEqual(errors, []);
  });
  await page.goto(appUrl);
  await page.getByRole('heading', {name: 'Estado del nodo', exact: true}).waitFor();
  return page;
}

const table = (page, label) => page.getByRole('table', {name: label, exact: true});
const pager = (page, label) => page.getByRole('navigation', {name: `Paginación de ${label}`, exact: true});
const previous = nav => nav.getByRole('button', {name: /^Página anterior de /});
const next = nav => nav.getByRole('button', {name: /^Página siguiente de /});
const status = (nav, text) => nav.getByRole('status').getByText(text, {exact: true}).waitFor();
const cellValues = (grid, column) => grid.locator(`tbody td:nth-child(${column})`).allTextContents();
const moduleButton = (page, label) => page.getByRole('navigation', {name: 'Secciones de módulos'})
  .getByRole('button', {name: label, exact: true});
const fitsViewport = async page => assert.equal(
  await page.evaluate(() => document.documentElement.scrollWidth <= window.innerWidth), true,
);

async function seedNode(page, profile, events = [], metric = null) {
  const state = fixture(`states/${profile}`);
  if (profile === 'sanitizador') state.payload.capabilities.sanitizador = true;
  if (profile === 'escudo') {
    state.payload.capabilities.capture = true;
    Object.assign(state.payload.module, {scan_status:'idle', scan_id:null, capture_status:'running'});
  }
  await page.evaluate(async ({state, events, metric}) => {
    const {controller} = await import('/src/controller.ts');
    const store = controller.store.getState();
    store.select(state.device_id);
    store.setLink('ble', 'connected');
    store.receive(state, 'ble', false, performance.now());
    for (const item of events) await controller.journal.append(item);
    await controller.loadHistory();
    if (metric) await controller.receive(metric, 'ble');
  }, {state, events, metric});
}

async function installPagedBle(page, collections) {
  await page.evaluate(async collections => {
    const {controller} = await import('/src/controller.ts');
    const snapshot = structuredClone(controller.store.getState().snapshot);
    const metadata = {...controller.store.getState().metadata};
    window.paginationBle = {collections, calls: []};
    // The app still sends real commands through its controller and handles correlated ACKs.
    controller.ble.readMetadata = async () => metadata;
    controller.ble.send = async command => {
      const {operation, args, command_id} = command.payload;
      window.paginationBle.calls.push({operation, args});
      let result;
      if (operation === 'sanitizador.rules.remove') {
        result = {kind: 'sanitizador.rule_removed', rule_id: args.rule_id};
      } else if (operation === 'escudo.scan') {
        Object.assign(snapshot.payload.module, {scan_status:'complete', scan_id:command_id});
        snapshot.payload.revision = ++metadata.revision;
        snapshot.uptime_ms = ++metadata.uptime_ms;
        await controller.receive(snapshot, 'ble');
        result = {kind:'job', job_id:command_id};
      } else if (operation === 'get_state') {
        result = {kind:'state', state:snapshot.payload};
      } else {
        const {kind, field, items} = collections[operation];
        const start = args.after === null ? 0 : Number(args.after.slice(1));
        const end = start + args.limit;
        const more = end < items.length;
        result = {kind, [field]: items.slice(start, end), more, next: more ? `p${end}` : null};
        if (kind === 'escudo.networks') result.scan_id = snapshot.payload.module.scan_id;
      }
      metadata.uptime_ms += 100;
      await controller.receive({
        version: 2, device_id: command.device_id, boot_id: command.boot_id, type: 'ack',
        seq: command.seq, message_id: `pagination-ack-${command.seq}`, uptime_ms: metadata.uptime_ms,
        timestamp: null, time_quality: 'unknown',
        payload: {command_id, status: 'applied', error: null, revision: metadata.revision, result},
      }, 'ble');
    };
  }, collections);
}

test('General pagina las 32 órdenes y los 256 eventos retenidos en orden', async t => {
  const page = await screen(t);
  const orders = table(page, 'Órdenes de esta sesión');
  const history = table(page, 'Historial de eventos');
  const orderNav = pager(page, 'Órdenes de esta sesión');
  const historyNav = pager(page, 'Historial de eventos');
  await page.getByText('No se han enviado órdenes en esta sesión.').waitFor();
  await page.getByText('No hay eventos recibidos para este nodo.').waitFor();
  assert.equal(await orderNav.count(), 0);
  assert.equal(await historyNav.count(), 0);

  const events = rows(258, i => event('system.status', i));
  await seedNode(page, 'idle', events);
  await page.evaluate(async () => {
    const {controller} = await import('/src/controller.ts');
    const {makeNodeCommand} = await import('/src/protocol.ts');
    const store = controller.store.getState();
    await controller.journal.confirmPage(store.deviceId,
      {next_cursor: 42, retained_from: 3, retained_to: 258, more: true, gap: true}, 0);
    await controller.loadHistory();
    for (let i = 1; i <= 34; i++) {
      const command = makeNodeCommand(store.metadata, {operation: 'get_state', args: {}}, `orden-${i}`);
      store.track(command, performance.now());
    }
  });

  await status(orderNav, 'Página 1 de 4 · 1–10 de 32');
  assert.ok(await previous(orderNav).isDisabled());
  assert.deepEqual(await orders.locator('tbody td:first-child small').allTextContents(), rows(10, i => `orden-${35 - i}`));
  await next(orderNav).focus();
  await page.keyboard.press('Enter');
  await status(orderNav, 'Página 2 de 4 · 11–20 de 32');
  await next(orderNav).click();
  await next(orderNav).click();
  await status(orderNav, 'Página 4 de 4 · 31–32 de 32');
  assert.ok(await next(orderNav).isDisabled());
  assert.deepEqual(await orders.locator('tbody td:first-child small').allTextContents(), ['orden-4', 'orden-3']);

  await status(historyNav, 'Página 1 de 26 · 1–10 de 256');
  const visibleIds = [];
  for (let index = 1; index <= 26; index++) {
    await status(historyNav, `Página ${index} de 26 · ${(index - 1) * 10 + 1}–${Math.min(index * 10, 256)} de 256`);
    visibleIds.push(...await history.locator('tbody td:first-child small').allTextContents());
    if (index < 26) await next(historyNav).click();
  }
  assert.deepEqual(visibleIds, events.slice(2).reverse().map(item => item.message_id));
  assert.ok(await next(historyNav).isDisabled());
  await page.getByText(/Cursor de página confirmado: 42/).waitFor();
  await page.getByText(/Discontinuidad reportada/).waitFor();
  await fitsViewport(page);

  await page.evaluate(async live => {
    const {controller} = await import('/src/controller.ts');
    await controller.receive(live, 'ble');
  }, event('system.status', 259));
  await status(historyNav, 'Página 26 de 26 · 251–256 de 256');
  assert.deepEqual(await history.locator('tbody td:first-child small').allTextContents(),
    ['system.status-009', 'system.status-008', 'system.status-007', 'system.status-006', 'system.status-005', 'system.status-004']);
  await page.getByText(/Cursor de página confirmado: 42/).waitFor();

  await page.evaluate(async () => {
    const {nodeStore} = await import('/src/store.ts');
    const state = nodeStore.getState();
    state.setHistory(state.deviceId, state.events.slice(0, 13), state.cursor, state.gap);
  });
  await status(historyNav, 'Página 2 de 2 · 11–13 de 13');
  await page.evaluate(async () => {
    const {controller} = await import('/src/controller.ts');
    await controller.loadHistory();
  });
  await status(historyNav, 'Página 2 de 26 · 11–20 de 256');
  await page.evaluate(async () => {
    const {nodeStore} = await import('/src/store.ts');
    const state = nodeStore.getState();
    const otherNode = 'pagination-other-node';
    state.select(otherNode);
    state.setHistory(otherNode, state.events.slice(0, 12).map(item => ({...item, device_id: otherNode})), 0, null);
  });
  await status(historyNav, 'Página 1 de 2 · 1–10 de 12');
  await page.getByText('No se han enviado órdenes en esta sesión.').waitFor();
});

test('Escudo pagina incidentes filtrados, catálogo BLE y archivos USB', async t => {
  const page = await screen(t);
  await seedNode(page, 'escudo');
  await page.evaluate(async events => {
    const {controller} = await import('/src/controller.ts');
    const id = controller.store.getState().deviceId;
    for (const item of events.slice(0, 11)) await controller.journal.append(item);
    await controller.journal.archiveAfterUsb(id);
    for (let i = 0; i < 10; i++) {
      await controller.journal.append(events[0]);
      await controller.journal.archiveAfterUsb(id);
    }
    for (const item of events) await controller.journal.append(item);
    await controller.loadHistory();
  }, rows(25, i => event(i > 12 ? 'escudo.deauth_burst' : 'escudo.evil_twin', i, {ssid: `Red observada ${i}`})));
  const network = fixture('acks/escudo.networks').payload.result.networks[0];
  const networks = rows(9, i => ({...network, ssid: `Red de catálogo ${i}`, bssid: `02:00:00:00:00:0${i}`}));
  await installPagedBle(page, {'escudo.networks': {kind: 'escudo.networks', field: 'networks', items: networks}});
  await moduleButton(page, 'Escudo Pasivo').click();

  const incidents = table(page, 'Incidentes e indicios');
  const incidentNav = pager(page, 'Incidentes e indicios');
  await status(incidentNav, 'Página 1 de 3 · 1–10 de 25');
  await next(incidentNav).click();
  await status(incidentNav, 'Página 2 de 3 · 11–20 de 25');
  const detector = page.getByLabel('Detector');
  await detector.selectOption('evil_twin');
  await status(incidentNav, 'Página 1 de 2 · 1–10 de 12');
  assert.ok((await cellValues(incidents, 1)).every(value => value.startsWith('Posible Evil Twin')));
  await next(incidentNav).click();
  await status(incidentNav, 'Página 2 de 2 · 11–12 de 12');
  await incidents.getByText('Ver evidencia (3)', {exact: true}).last().click();
  await incidents.getByText(/Evento #1 · escudo.evil_twin-001/).waitFor();
  await detector.selectOption('karma_indication');
  await page.getByText('No hay incidentes para este detector.').waitFor();
  assert.equal(await incidents.count(), 0);
  assert.equal(await incidentNav.count(), 0);

  const catalogNav = pager(page, 'Redes cercanas');
  await page.getByRole('button', {name: 'Escanear redes', exact: true}).click();
  const loadNetworks = page.getByRole('button', {name: 'Cargar más redes'});
  await loadNetworks.waitFor();
  assert.equal(await catalogNav.count(), 0);
  await loadNetworks.click();
  await status(catalogNav, 'Página 1 de 2 · 1–4 de 8');
  await next(catalogNav).click();
  await status(catalogNav, 'Página 2 de 2 · 5–8 de 8');
  await page.getByRole('button', {name: 'Seleccionar 02:00:00:00:00:05', exact: true}).waitFor();
  await loadNetworks.click();
  await status(catalogNav, 'Página 2 de 3 · 5–8 de 9');
  await next(catalogNav).click();
  await page.getByRole('heading', {name: 'Red de catálogo 9', exact: true}).waitFor();
  assert.deepEqual(await page.evaluate(() => window.paginationBle.calls
    .filter(call => call.operation === 'escudo.networks').map(call => call.args.after)), [null, 'p4', 'p8']);

  await page.getByText('Después de reinstalar el firmware por USB', {exact: true}).click();
  const archiveNav = pager(page, 'Archivos de historial USB');
  await status(archiveNav, 'Página 1 de 2 · 1–10 de 11');
  await next(archiveNav).click();
  await status(archiveNav, 'Página 2 de 2 · 11–11 de 11');
  await page.getByText(/^Anterior · .* · 11 eventos$/).click();
  const archiveEvents = page.getByRole('list', {name: /^Eventos del archivo USB/});
  const archiveEventNav = page.getByRole('navigation', {name: /^Paginación de Eventos del archivo USB/});
  await status(archiveEventNav, 'Página 1 de 2 · 1–10 de 11');
  assert.equal(await archiveEvents.getByRole('listitem').count(), 10);
  await next(archiveEventNav).click();
  await status(archiveEventNav, 'Página 2 de 2 · 11–11 de 11');
  await archiveEvents.getByText('Registro original', {exact: true}).click();
  await archiveEvents.getByText(/escudo.evil_twin-011/).waitFor();
  await fitsViewport(page);
});

test('Cebo muestra todos los intentos retenidos y sus dos filas de actividad', async t => {
  const page = await screen(t);
  await seedNode(page, 'cebo', rows(23, i => event('cebo.http-benign', i, {source_ipv4: `192.0.2.${i}`})), fixture('metrics/cebo'));
  await moduleButton(page, 'Cebo de Red Local').click();
  await page.getByRole('dialog', {name: 'Conectividad del nodo'}).getByRole('button', {name: 'Cancelar'}).click();
  const activity = table(page, 'Actividad de Cebo');
  assert.deepEqual(await cellValues(activity, 1), ['HTTP', 'Telnet']);
  assert.equal(await pager(page, 'Actividad de Cebo').count(), 0);
  const access = table(page, 'Intentos de acceso');
  const nav = pager(page, 'Intentos de acceso');
  await status(nav, 'Página 1 de 3 · 1–10 de 23');
  assert.deepEqual(await cellValues(access, 2), rows(10, i => `192.0.2.${24 - i}`));
  await next(nav).click();
  await next(nav).click();
  await status(nav, 'Página 3 de 3 · 21–23 de 23');
  assert.deepEqual(await cellValues(access, 2), ['192.0.2.3', '192.0.2.2', '192.0.2.1']);
  await previous(nav).click();
  await status(nav, 'Página 2 de 3 · 11–20 de 23');
  await fitsViewport(page);
});

test('Sanitizador pagina clientes, reglas y todos los bloqueos del historial', async t => {
  const page = await screen(t);
  await seedNode(page, 'sanitizador', rows(18, i => event('sanitizador.dns', i, {domain: `bloqueo-${i}.example`})));
  const client = fixture('acks/sanitizador.clients').payload.result.clients[0];
  const clients = rows(9, i => ({...client, mac: `02:00:00:00:00:0${i}`, ipv4: `192.0.2.${i}`}));
  const rule = fixture('acks/sanitizador.rules').payload.result.rules[0];
  const rules = rows(5, i => ({...rule, rule_id: `rule-${i}`, domain: `regla-${i}.example`}));
  await installPagedBle(page, {
    'sanitizador.clients': {kind: 'sanitizador.clients', field: 'clients', items: clients},
    'sanitizador.rules.list': {kind: 'sanitizador.rules', field: 'rules', items: rules},
  });
  await moduleButton(page, 'Auditor y Sanitizador').click();
  const clientsNav = pager(page, 'Clientes conectados');
  const moreClients = page.getByRole('button', {name: 'Cargar más', exact: true});
  const clientTable = table(page, 'Clientes conectados');
  await page.getByText('Pulsa «Actualizar lista» para consultar al nodo.').waitFor();
  await page.getByRole('button', {name: 'Actualizar lista'}).click();
  await clientTable.getByText('192.0.2.1', {exact: true}).waitFor();
  assert.equal(await clientsNav.count(), 0);
  await moreClients.click();
  await status(clientsNav, 'Página 1 de 2 · 1–4 de 8');
  await next(clientsNav).click();
  assert.deepEqual(await cellValues(clientTable, 2), ['192.0.2.5', '192.0.2.6', '192.0.2.7', '192.0.2.8']);
  await moreClients.click();
  await next(clientsNav).click();
  await status(clientsNav, 'Página 3 de 3 · 9–9 de 9');
  await page.evaluate(() => { window.paginationBle.collections['sanitizador.clients'].items.length = 0; });
  await page.getByRole('button', {name: 'Actualizar lista'}).click();
  await page.getByText('No hay clientes conectados.').waitFor();
  assert.equal(await clientsNav.count(), 0);

  const rulesNav = pager(page, 'Reglas');
  const ruleTable = table(page, 'Reglas');
  await page.getByRole('button', {name: 'Actualizar reglas'}).click();
  await page.getByRole('button', {name: 'Cargar más reglas'}).click();
  await next(rulesNav).click();
  await status(rulesNav, 'Página 2 de 2 · 5–5 de 5');
  assert.match((await cellValues(ruleTable, 1))[0], /^regla-5\.example/);
  await ruleTable.getByRole('button', {name: 'Quitar', exact: true}).click();
  await ruleTable.getByRole('row').filter({hasText: 'regla-1.example'}).waitFor();
  assert.equal(await rulesNav.count(), 0);
  assert.deepEqual(await page.evaluate(() => window.paginationBle.calls), [
    {operation: 'sanitizador.clients', args: {after: null, limit: 4}},
    {operation: 'sanitizador.clients', args: {after: 'p4', limit: 4}},
    {operation: 'sanitizador.clients', args: {after: 'p8', limit: 4}},
    {operation: 'sanitizador.clients', args: {after: null, limit: 4}},
    {operation: 'sanitizador.rules.list', args: {after: null, limit: 4}},
    {operation: 'sanitizador.rules.list', args: {after: 'p4', limit: 4}},
    {operation: 'sanitizador.rules.remove', args: {rule_id: 'rule-5'}},
  ]);

  const dns = table(page, 'Dominios bloqueados recientes');
  const dnsNav = pager(page, 'Dominios bloqueados recientes');
  await status(dnsNav, 'Página 1 de 2 · 1–10 de 18');
  await next(dnsNav).click();
  await status(dnsNav, 'Página 2 de 2 · 11–18 de 18');
  assert.match((await cellValues(dns, 1)).at(-1), /^bloqueo-1\.example/);
  assert.equal(await dns.locator('tbody tr').count(), 8);
  await fitsViewport(page);
});
