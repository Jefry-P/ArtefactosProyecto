import 'fake-indexeddb/auto';
import {test} from 'node:test';
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {dataViewToHexString} from '@capacitor-community/bluetooth-le';
import {decodeAnyMessage, encodeAnyMessage, fragmentMessage} from '@sentinel/contracts';
import {BleTransport} from '../src/transports/ble';
import type {NodeAck, NodeCommand, NodeMessage, NodeState} from '../src/protocol';
import type {BleNotificationIssue, TransportSink} from '../src/transports/types';
import {createNodeStore} from '../src/store';
import {NodeController} from '../src/controller';
import {EventJournal} from '../src/journal';
import {MqttTransport} from '../src/transports/mqtt';

const state = decodeAnyMessage(readFileSync(new URL('../../contracts/fixtures/v2/states/idle.valid.json', import.meta.url))) as NodeState;
const lanState = decodeAnyMessage(readFileSync(new URL('../../contracts/fixtures/v2/states/cebo-lan.valid.json', import.meta.url))) as NodeState;
const rejection = decodeAnyMessage(readFileSync(new URL('../../contracts/fixtures/v2/acks/rejected.valid.json', import.meta.url))) as NodeAck;
const command = decodeAnyMessage(readFileSync(new URL('../../contracts/fixtures/v2/commands/get_state.valid.json', import.meta.url))) as NodeCommand;
const metadata = {version: state.version, device_id: state.device_id, boot_id: state.boot_id, revision: state.payload.revision,
  uptime_ms: state.uptime_ms, max_message_bytes: 2048};
const deviceId = '00:11:22:33:44:55';
const never = () => new Promise<never>(() => {});

function setup() {
  const statuses: string[] = [];
  const errors: string[] = [];
  const notifications: (BleNotificationIssue | null)[] = [];
  const messages: string[] = [];
  const listeners = new Map<string, (event: {value: string | DataView}) => void>();
  const sink: TransportSink = {
    status: (_, status) => statuses.push(status),
    error: error => errors.push(error),
    bleNotification: issue => notifications.push(issue),
    message: message => messages.push(message.message_id),
    metadata: () => {},
  };
  const readResult = {value: dataViewToHexString(new DataView(new TextEncoder().encode(JSON.stringify(metadata)).buffer))};
  const bridge: NonNullable<ConstructorParameters<typeof BleTransport>[1]> = {
    async initialize() {}, async isEnabled() {return {value: true};}, async requestEnable() {},
    async requestDevice() {return {deviceId};}, async connect() {},
    async isBonded() {return {value: true};}, async createBond() {}, async startNotifications() {},
    async read() {return readResult;}, async write() {}, async disconnect() {},
    async addListener(key, callback) {
      const listener = callback as (event: {value: string | DataView}) => void;
      listeners.set(key, listener);
      return {async remove() {if (listeners.get(key) === listener) listeners.delete(key);}};
    },
  };
  const nativeEvent = (prefix: string) => {
    const listener = [...listeners].find(([key]) => key.startsWith(prefix))?.[1];
    assert.ok(listener, `falta listener nativo ${prefix}`);
    return listener;
  };
  return {transport: new BleTransport(sink, bridge, () => 'android'), bridge, statuses, errors, notifications, messages, listeners, nativeEvent, readResult};
}

function frame(listener: ReturnType<ReturnType<typeof setup>['nativeEvent']>, packet: Uint8Array) {
  listener({value: dataViewToHexString(new DataView(packet.buffer, packet.byteOffset, packet.byteLength))});
}

test('a loss cancels a native read and queued send, then ignores old callbacks on the same device', async () => {
  const s = setup();
  await s.transport.connect();
  const oldDisconnect = s.nativeEvent('disconnected|');
  const oldNotification = s.nativeEvent('notification|');
  let startRead!: () => void;
  const reading = new Promise<void>(resolve => {startRead = resolve;});
  s.bridge.read = () => {startRead(); return never();};
  let writes = 0;
  s.bridge.write = async () => {writes++;};
  const query = assert.rejects(s.transport.readMetadata(), /desconectado/);
  const queued = assert.rejects(s.transport.send(command), /desconectado/);
  await reading;

  const packets = fragmentMessage(encodeAnyMessage(state), 1, 23);
  frame(oldNotification, packets[0]);
  oldDisconnect({value: ''});
  await Promise.all([query, queued]);
  assert.equal(writes, 0);

  s.bridge.read = async () => s.readResult;
  await s.transport.connect();
  oldDisconnect({value: ''});
  for (const packet of packets) frame(oldNotification, packet);
  assert.equal(s.statuses.at(-1), 'connected');
  assert.equal(s.listeners.size, 2);
  assert.deepEqual(s.messages, []);
  assert.deepEqual(s.errors, []);
  const currentNotification = s.nativeEvent('notification|');
  for (const packet of packets) frame(currentNotification, packet);
  assert.deepEqual(s.messages, [state.message_id]);
  await s.transport.send(command);
  assert.ok(writes > 0);
  await s.transport.disconnect();
  assert.equal(s.listeners.size, 0);
});

test('a cut during a fragmented write never resumes fragments on the replacement session', async () => {
  const s = setup();
  await s.transport.connect();
  let startWrite!: () => void;
  let finishWrite!: () => void;
  const writing = new Promise<void>(resolve => {startWrite = resolve;});
  let writes = 0;
  s.bridge.write = () => {
    writes++;
    startWrite();
    return new Promise<void>(resolve => {finishWrite = resolve;});
  };
  const sent = assert.rejects(s.transport.send(command), /desconectado/);
  await writing;
  s.nativeEvent('disconnected|')({value: ''});
  await sent;
  await s.transport.connect();
  finishWrite();
  await Promise.resolve();
  assert.equal(writes, 1);
  await s.transport.disconnect();
});

test('a bridge call without a response or loss callback times out and releases the connection', async t => {
  t.mock.timers.enable({apis: ['setTimeout']});
  const s = setup();
  await s.transport.connect();
  let startRead!: () => void;
  const reading = new Promise<void>(resolve => {startRead = resolve;});
  s.bridge.read = () => {startRead(); return never();};
  const query = assert.rejects(s.transport.readMetadata(), /tiempo de espera/);
  await reading;
  t.mock.timers.tick(6000);
  await query;
  assert.equal(s.statuses.at(-1), 'disconnected');
  assert.equal(s.errors.length, 1);
  s.bridge.read = async () => s.readResult;
  await s.transport.connect();
  assert.equal(s.statuses.at(-1), 'connected');
  await s.transport.disconnect();
});

test('malformed, unexpected and valid BLE notifications leave the connected session usable', {timeout:3000}, async t => {
  const s = setup();
  const store = createNodeStore();
  const controller = new NodeController(store, new EventJournal(), sink => ({
    ble: new BleTransport(sink, s.bridge, () => 'android'),
    mqtt: new MqttTransport(sink),
  }));
  await controller.connectBle();
  t.after(() => controller.ble.disconnect());
  store.getState().setError('Error independiente');
  const notify = s.nativeEvent('notification|');
  notify({value: ''});
  assert.equal(store.getState().bleNotification, 'invalid');
  assert.equal(store.getState().links.ble, 'connected');
  assert.equal(store.getState().error, 'Error independiente');
  const sendNotification = (message: NodeMessage, transferId: number) => {
    for (const packet of fragmentMessage(encodeAnyMessage(message), transferId, 23)) frame(notify, packet);
  };
  sendNotification({...state, device_id: 'different-device'}, 1);
  sendNotification(command, 2);
  assert.equal(store.getState().bleNotification, 'invalid');
  assert.equal(store.getState().snapshot, null);
  assert.equal((await controller.ble.readMetadata()).device_id, state.device_id);
  const rejectedId = await controller.send({operation:'get_state',args:{}}, 'ble');
  const rejected = new Promise<void>(resolve => controller.observeMessages(message => {
    if(message.type==='ack')resolve();
  }));
  sendNotification({...rejection, payload:{...rejection.payload, command_id:rejectedId}}, 3);
  await rejected;
  assert.equal(store.getState().commands.find(item => item.id===rejectedId)?.error, 'invalid_state');
  assert.equal(store.getState().bleNotification, null);
  notify({value: ''});
  const delivered = new Promise<void>(resolve => controller.observeMessages(() => resolve()));
  sendNotification(lanState, 4);
  await delivered;
  const snapshot=store.getState().snapshot;
  assert.equal(snapshot?.message_id, lanState.message_id);
  assert.ok(snapshot?.version===2&&snapshot.payload.profile==='cebo');
  assert.equal(snapshot.payload.module.lan_ipv4, '192.0.2.24');
  assert.equal(store.getState().bleNotification, null);
  assert.equal(store.getState().error, 'Error independiente');
  assert.equal(store.getState().links.ble, 'connected');
});

test('an incomplete BLE notification times out without disconnecting', async t => {
  t.mock.timers.enable({apis: ['setTimeout']});
  const s = setup();
  await s.transport.connect();
  t.after(() => s.transport.disconnect());
  const notify = s.nativeEvent('notification|');
  frame(notify, fragmentMessage(encodeAnyMessage(state), 1, 23)[0]);
  t.mock.timers.tick(10000);
  assert.deepEqual(s.notifications, ['incomplete']);
  assert.deepEqual(s.errors, []);
  assert.equal(s.statuses.at(-1), 'connected');
  for (const packet of fragmentMessage(encodeAnyMessage(state), 2, 23)) frame(notify, packet);
  assert.deepEqual(s.notifications, ['incomplete', null]);
  assert.deepEqual(s.messages, [state.message_id]);
});
