import 'fake-indexeddb/auto';
import {test} from 'node:test';
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {decodeAnyMessage} from '@sentinel/contracts';
import {NodeController} from '../src/controller';
import {EventJournal} from '../src/journal';
import {createNodeStore} from '../src/store';
import type {NodeAck, NodeCommand, NodeEvent, NodeState} from '../src/protocol';

function fixture(path: string) {
  return decodeAnyMessage(readFileSync(new URL(`../../contracts/fixtures/v2/${path}.valid.json`, import.meta.url)));
}

function setup() {
  const store = createNodeStore();
  const journal = new EventJournal(`ble-recovery-${crypto.randomUUID()}`);
  const initial = fixture('states/cebo') as NodeState;
  let state = initial;
  const metadata = () => ({
    version: state.version, device_id: state.device_id, boot_id: state.boot_id, revision: state.payload.revision,
    uptime_ms: state.uptime_ms, max_message_bytes: 2048 as const,
  });
  const ble: NodeCommand[] = [];
  const mqtt: NodeCommand[] = [];
  let poll: (() => Promise<void>) | undefined;
  const controller = new NodeController(store, journal, sink => ({
    ble: {
      channel: 'ble',
      async connect() {sink.status('ble', 'connecting'); sink.status('ble', 'connected'); return metadata();},
      async readMetadata() {return metadata();},
      startPolling(refresh) {poll = refresh;},
      async send(command) {ble.push(command);},
      async disconnect() {sink.status('ble', 'disconnected');},
    },
    mqtt: {
      channel: 'mqtt',
      async connect() {sink.status('mqtt', 'connected');},
      async send(command) {mqtt.push(command);},
      async disconnect() {sink.status('mqtt', 'disconnected');},
    },
  }), () => 100);
  return {store, journal, controller, initial, ble, mqtt, poll: () => poll!, setState: (next: NodeState) => {state = next;}};
}

const operations = (commands: NodeCommand[]) => commands.map(command => command.payload.operation);
const stopMode = {operation: 'set_mode', args: {mode: 'idle'}} as const;

function event(cursor: number, boot: string): NodeEvent {
  const base = fixture('events/system.booted') as NodeEvent;
  return {...base, boot_id: boot, message_id: `event-${cursor}`, payload: {...base.payload, journal_seq: cursor}} as NodeEvent;
}

function pageAck(command: NodeCommand, next: number, more = false): NodeAck {
  assert.equal(command.version, 2);
  return {
    version: 2, type: 'ack', device_id: command.device_id, boot_id: command.boot_id,
    message_id: `ack-${command.payload.command_id}`, seq: 5, uptime_ms: command.uptime_ms + 10,
    timestamp: null, time_quality: 'unknown',
    payload: {command_id: command.payload.command_id, status: 'applied', revision: command.payload.expected_revision,
      error: null, result: {kind: 'events', next_cursor: next, retained_from: 1, retained_to: more ? next + 1 : next, more, gap: false}},
  };
}

test('the same boot can confirm a lost mutation, while queued mutations stay on their original BLE session', async () => {
  const s = setup();
  await s.controller.connectBle();
  await s.controller.receive(s.initial, 'ble');
  s.store.getState().setLink('mqtt', 'connected');
  const priorPoll = s.poll();
  const send = s.controller.ble.send.bind(s.controller.ble);
  let attempted!: (command: NodeCommand) => void;
  let failWrite!: () => void;
  const writing = new Promise<NodeCommand>(resolve => {attempted = resolve;});
  s.controller.ble.send = async command => {
    await send(command);
    if (command.payload.operation !== 'set_mode') return;
    attempted(command);
    await new Promise<never>((_, reject) => {failWrite = () => reject(new Error('GATT desconectado'));});
  };

  const first = assert.rejects(s.controller.send(stopMode), /Resultado pendiente/);
  const original = await writing;
  const queued = assert.rejects(s.controller.send(stopMode), /sesión BLE cambió/);
  await s.controller.ble.disconnect();
  assert.equal(s.store.getState().commands.find(c => c.id === original.payload.command_id)?.status, 'pending');
  failWrite();
  await Promise.all([first, queued]);
  await s.controller.connectBle();
  await assert.rejects(priorPoll(), /desconectado/);

  const idle = fixture('states/idle') as NodeState;
  idle.payload.revision = original.payload.expected_revision + 1;
  idle.payload.last_command_id = original.payload.command_id;
  idle.uptime_ms = s.initial.uptime_ms + 100;
  await s.controller.receive(idle, 'ble');
  assert.equal(s.store.getState().commands.find(c => c.id === original.payload.command_id)?.status, 'applied');
  assert.equal(operations(s.ble).filter(op => op === 'set_mode').length, 1);
  assert.ok(operations(s.mqtt).every(op => op === 'get_state'));
});

test('a new boot interrupts pending mutations and resumes a partial page from its confirmed cursor', async () => {
  const s = setup();
  const id = s.initial.device_id;
  const one = event(1, s.initial.boot_id);
  const two = event(2, s.initial.boot_id);
  await s.journal.append(one);
  await s.journal.confirmPage(id, {next_cursor: 1, retained_from: 1, retained_to: 1, more: false, gap: false}, 0);
  await s.controller.connectBle();
  await s.controller.receive(s.initial, 'ble');
  const page = s.ble[1];
  await s.controller.receive(two, 'ble');
  const mutation = await s.controller.send(stopMode);
  const oldAck = pageAck(page, 2, true);
  const lateDelivery = s.controller.receive(oldAck, 'ble');
  await s.controller.ble.disconnect();
  await lateDelivery;
  assert.equal((await s.journal.read(id)).cursor, 1);
  assert.equal(s.store.getState().commands.find(c => c.id === page.payload.command_id)?.status, 'interrupted');

  const restarted = {...fixture('states/idle'), boot_id: 'boot-restarted', uptime_ms: 50} as NodeState;
  s.setState(restarted);
  await s.controller.connectBle();
  assert.equal(s.store.getState().stale, true);
  assert.equal(s.store.getState().commands.find(c => c.id === mutation)?.status, 'interrupted');
  assert.match(s.store.getState().commands.find(c => c.id === mutation)?.error ?? '', /resultado es desconocido/);
  assert.deepEqual(operations(s.ble), ['get_state', 'read_events', 'set_mode', 'get_state', 'read_events']);
  const recovery = s.ble.at(-1)!;
  assert.equal(recovery.payload.operation, 'read_events');
  assert.equal(recovery.payload.args.after_cursor, 1);
  assert.equal(recovery.boot_id, restarted.boot_id);

  await s.controller.receive(restarted, 'ble');
  await s.controller.receive(s.initial, 'mqtt');
  await s.controller.receive(oldAck, 'ble');
  assert.equal(s.store.getState().snapshot?.boot_id, restarted.boot_id);
  assert.equal((await s.journal.read(id)).cursor, 1);
  await s.controller.receive(two, 'ble');
  await s.controller.receive(event(3, restarted.boot_id), 'ble');
  await s.controller.receive(pageAck(recovery, 3), 'ble');
  assert.equal(s.store.getState().cursor, 3);
  assert.deepEqual(s.store.getState().events.map(item => item.message_id), ['event-3', 'event-2', 'event-1']);
  assert.equal((await s.journal.archives(id)).length, 0);
});
