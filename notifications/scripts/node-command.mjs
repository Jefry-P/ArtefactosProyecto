#!/usr/bin/env node
// Envía una orden v2 a un nodo por MQTT y muestra su ACK. Es una herramienta de
// PRUEBA: la app todavía no tiene controles para cebo.stats ni cebo.configure.
// Espera un estado EN VIVO del nodo (se publica cada 5 s) para tomar su boot_id,
// su revisión y su uptime, porque las órdenes caducan a los 30 s del uptime del
// nodo y exigen la revisión vigente. Solo funciona con el nodo en modo Cebo
// (es el único modo con MQTT) y con el broker alcanzable.
//
//   node scripts/node-command.mjs <device_id> get_state
//   node scripts/node-command.mjs <device_id> cebo.stats
//   node scripts/node-command.mjs <device_id> cebo.configure --max 3 --idle 20000
//   node scripts/node-command.mjs <device_id> cebo.stop | cebo.start
//   node scripts/node-command.mjs <device_id> set_mode --mode idle
//   opciones: --broker mqtt://127.0.0.1:1883
import {randomBytes} from 'node:crypto';
import mqtt from 'mqtt';
import {checkModuleAckForCommand, decodeModuleMessage, makeModuleCommand, mqttTopic} from '@sentinel/contracts';

const args = process.argv.slice(2);
const flag = (name, fallback) => {
  const i = args.indexOf(name);
  return i >= 0 ? args[i + 1] : fallback;
};
const [deviceId, operation] = args;
const brokerUrl = flag('--broker', 'mqtt://127.0.0.1:1883');
const fail = (message, code = 1) => { console.error(message); process.exit(code); };

let request;
switch (operation) {
  case 'get_state':
  case 'cebo.stats':
  case 'cebo.start':
  case 'cebo.stop':
    request = {operation, args: {}};
    break;
  case 'cebo.configure':
    request = {operation, args: {http_enabled: true, telnet_enabled: true,
      max_connections: Number(flag('--max')), idle_timeout_ms: Number(flag('--idle'))}};
    break;
  case 'set_mode':
    request = {operation, args: {mode: flag('--mode')}};
    break;
  default:
    fail('Uso: node scripts/node-command.mjs <device_id> <get_state|cebo.stats|cebo.start|cebo.stop|cebo.configure|set_mode> ' +
      '[--max N --idle MS | --mode idle|cebo] [--broker mqtt://127.0.0.1:1883]');
}
if (!deviceId) fail('Falta el device_id (node-aabbccddeeff).');

const stateTopic = mqttTopic(2, deviceId, 'state');
const ackTopic = mqttTopic(2, deviceId, 'acks');
const commandTopic = mqttTopic(2, deviceId, 'commands');

const client = await mqtt.connectAsync(brokerUrl, {protocolVersion: 4, clientId: `sentinel-cmd-${randomBytes(4).toString('hex')}`,
  clean: true, connectTimeout: 8000}).catch(() => fail(`No se pudo conectar al broker ${brokerUrl}.`));
let live = null, retainedSeen = false, acked = null, commandId = null;
client.on('message', (topic, payload, packet) => {
  let message;
  try { message = decodeModuleMessage(payload); } catch { return; }
  if (topic === stateTopic && message.type === 'state') {
    if (packet.retain) retainedSeen = true;
    else live = {message, at: Date.now()};
  } else if (topic === ackTopic && message.type === 'ack' && message.payload.command_id === commandId) acked = message;
});
await client.subscribeAsync([stateTopic, ackTopic], {qos: 1});

const waitFor = async (predicate, ms) => {
  const limit = Date.now() + ms;
  while (Date.now() < limit) {
    if (predicate()) return true;
    await new Promise(resolve => setTimeout(resolve, 50));
  }
  return false;
};

if (!await waitFor(() => live, 15000)) {
  fail(retainedSeen
    ? 'Solo hay un estado antiguo (retained): el nodo no está publicando. ¿Sigue en modo Cebo y conectado al broker?'
    : `No llega ningún estado de ${deviceId}. ¿El nodo está en modo Cebo, con el Wi-Fi y el URI MQTT configurados?`, 2);
}
const state = live.message;
console.log(`Estado en vivo: perfil=${state.payload.profile} fase=${state.payload.phase} revisión=${state.payload.revision}`);

commandId = `cmd-${randomBytes(6).toString('hex')}`;
let command;
try {
  command = makeModuleCommand({version: 2, device_id: state.device_id, boot_id: state.boot_id, revision: state.payload.revision,
    uptime_ms: state.uptime_ms, max_message_bytes: 2048}, request, commandId, Math.min(Date.now() - live.at, 15000));
} catch { fail('La orden no cumple el contrato (revisa --max entre 1 y 6 y --idle entre 1000 y 60000).'); }
await client.publishAsync(commandTopic, JSON.stringify(command), {qos: 1, retain: false});
console.log(`Orden enviada: ${operation} (${commandId})`);

if (!await waitFor(() => acked, 15000)) {
  await client.endAsync();
  fail(operation === 'set_mode'
    ? 'Sin ACK. Si cambiaste a idle es normal: el nodo cierra MQTT antes de poder confirmarlo. Compruébalo con otra orden o por BLE.'
    : 'Sin ACK en 15 s. Revisa el monitor serie del nodo.', 2);
}
const rejection = checkModuleAckForCommand(command, acked);
const {status, error, revision, result} = acked.payload;
console.log(`ACK: ${status}${error ? ` · error=${error}` : ''} · revisión=${revision}${rejection ? ` · (incoherente: ${rejection})` : ''}`);
if (result) console.log(JSON.stringify(result, null, 2));
await client.endAsync();
process.exit(status === 'applied' && !rejection ? 0 : 1);
