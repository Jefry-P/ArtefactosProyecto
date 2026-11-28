// SIMULATED Sentinel Node over MQTT. This is NOT firmware and runs no real module.
// It reuses the same in-memory SimulatedNode as the app's demo mode, speaks the v2 contract,
// and marks every event origin:"simulated". Lab use only (anonymous LAN broker).
//
//   node --import tsx simulator/mqtt-node.ts [--broker mqtt://localhost:1883] [--device sentinel-demo]
import {randomUUID} from 'node:crypto';
import mqtt from 'mqtt';
import {decodeAnyMessage, encodeAnyMessage, mqttTopic, MQTT_POLICY, type TopicKind} from '@sentinel/contracts';
import {SimulatedNode} from '../app/src/features/demo/simulatedNode';

function option(name: string, fallback: string): string {
  const index = process.argv.indexOf(`--${name}`);
  return index >= 0 && process.argv[index + 1] ? process.argv[index + 1] : fallback;
}
const broker = option('broker', 'mqtt://localhost:1883');
const device = option('device', 'sentinel-demo');
if (!/^[A-Za-z0-9._:-]{1,64}$/.test(device)) { console.error('ID de nodo inválido.'); process.exit(1); }

// A node that is physically in Cebo, with Wi-Fi and the broker connected. The contract only allows
// MQTT control while the profile is Cebo, so this is the state worth simulating.
const node = new SimulatedNode({deviceId: device, profile: 'cebo', links: {ble: 'advertising', wifi: 'connected', mqtt: 'connected'}});
const topic = (kind: TopicKind) => mqttTopic(2, device, kind);
const kindOf = (type: string): TopicKind => type === 'event' ? 'events' : type === 'ack' ? 'acks' : type === 'state' ? 'state' : 'metrics';

const client = mqtt.connect(broker, {
  protocolVersion: 5, clientId: `sim-${device.slice(0, 20)}-${randomUUID().slice(0, 8)}`, clean: true, reconnectPeriod: 2000,
  will: {topic: topic('availability'), payload: Buffer.from('offline'), qos: MQTT_POLICY.availability.qos, retain: MQTT_POLICY.availability.retain},
});

function publish(message: {type: string}): void {
  const kind = kindOf(message.type), policy = MQTT_POLICY[kind];
  client.publish(topic(kind), Buffer.from(encodeAnyMessage(message as never)), {qos: policy.qos, retain: policy.retain});
}
function log(text: string): void { console.log(`[${new Date().toISOString().slice(11, 19)}] ${text}`); }

let ticker: ReturnType<typeof setInterval> | undefined;
let heartbeat: ReturnType<typeof setInterval> | undefined;
let leaving = false;

client.on('connect', () => {
  log(`Conectado a ${broker}. Nodo SIMULADO "${device}" en modo Cebo.`);
  client.publish(topic('availability'), Buffer.from('online'), {qos: MQTT_POLICY.availability.qos, retain: MQTT_POLICY.availability.retain});
  publish(node.state());
  client.subscribe(topic('commands'), {qos: MQTT_POLICY.commands.qos});
  clearInterval(ticker);
  ticker = setInterval(() => { for (const message of node.tick()) publish(message); }, 1000);
  // The real firmware republishes its state every 5 s while online (runtime.cpp). The app treats a state as
  // live for only 15 s, so without this heartbeat it would turn stale and refuse to send commands over MQTT.
  clearInterval(heartbeat);
  heartbeat = setInterval(() => publish(node.state()), 5000);
});

client.on('message', (_topic, payload, packet) => {
  if (packet.retain) { log('Orden retenida ignorada (una orden nunca debe ejecutarse desde un mensaje retenido).'); return; }
  try {
    const command = decodeAnyMessage(payload);
    if (command.type !== 'command') return;
    const operation = command.version === 2 ? command.payload.operation : '(v1)';
    const replies = node.handle(command, 'mqtt');
    const ack = replies.find(m => m.type === 'ack');
    const outcome = ack && ack.type === 'ack' ? (ack.payload.error ?? ack.payload.status) : 'sin respuesta';
    log(`Orden ${operation} -> ${outcome}`);
    for (const message of replies) publish(message);
    if (node.currentProfile() !== 'cebo' && !leaving) {
      leaving = true;
      log('El nodo salió de Cebo: como en un nodo real, cierra el canal MQTT. Reinicia este simulador para volver a Cebo.');
      setTimeout(() => shutdown(), 500);
    }
  } catch {
    log('Mensaje inválido descartado.');
  }
});
client.on('error', error => log(`Error MQTT: ${error.message}`));
client.on('close', () => log('Conexión cerrada.'));

function shutdown(): void {
  clearInterval(ticker);
  clearInterval(heartbeat);
  client.publish(topic('availability'), Buffer.from('offline'), {qos: MQTT_POLICY.availability.qos, retain: MQTT_POLICY.availability.retain}, () => {
    client.end(true, () => process.exit(0));
  });
}
process.on('SIGINT', shutdown);
process.on('SIGTERM', shutdown);
