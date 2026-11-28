#!/usr/bin/env node
// Genera la configuración privada para una PRUEBA LOCAL del componente de
// notificaciones: broker MQTT en este PC, receptor de webhook y API de estado
// en el bucle local (sin TLS). Escribe `config/notifications.json` y la
// credencial de pruebas en `config/local-test-token.txt`; ambos están ignorados
// por Git. No usar esta configuración fuera de una prueba en el propio PC.
//
//   node scripts/local-test-config.mjs node-aabbccddeeff [--broker 127.0.0.1:1883] [--webhook-port 9099] [--force]
import {createHash, randomBytes} from 'node:crypto';
import {existsSync, mkdirSync, writeFileSync} from 'node:fs';
import {dirname, join} from 'node:path';
import {fileURLToPath} from 'node:url';

const args = process.argv.slice(2);
const flag = (name, fallback) => {
  const i = args.indexOf(name);
  return i >= 0 ? args[i + 1] : fallback;
};
const deviceId = args.find(a => !a.startsWith('--') && a !== flag('--broker') && a !== flag('--webhook-port'));
if (!deviceId || !/^[A-Za-z0-9._:-]{1,64}$/.test(deviceId)) {
  console.error('Uso: node scripts/local-test-config.mjs <device_id> [--broker 127.0.0.1:1883] [--webhook-port 9099] [--force]\n' +
    'El device_id tiene la forma node-aabbccddeeff (la MAC STA de la ESP32 en minúsculas, sin separadores).');
  process.exit(1);
}
const broker = flag('--broker', '127.0.0.1:1883');
const webhookPort = Number(flag('--webhook-port', '9099'));
if (!/^[A-Za-z0-9.-]+:\d{1,5}$/.test(broker) || !Number.isInteger(webhookPort)) {
  console.error('Valores inválidos en --broker (host:puerto) o --webhook-port.');
  process.exit(1);
}

const config = join(dirname(fileURLToPath(import.meta.url)), '..', 'config');
const file = join(config, 'notifications.json');
const tokenFile = join(config, 'local-test-token.txt');
if (existsSync(file) && !args.includes('--force')) {
  console.error(`Ya existe ${file}. Usa --force para sobrescribirlo (se generará una credencial nueva).`);
  process.exit(1);
}

const token = randomBytes(32).toString('base64url');
mkdirSync(config, {recursive: true});
writeFileSync(tokenFile, token, {mode: 0o600});
writeFileSync(file, JSON.stringify({
  mqtt: {url: `mqtt://${broker}`, client_id: 'sentinel-notifications-local'},
  nodes: [{device_id: deviceId, token_sha256: createHash('sha256').update(token).digest('hex')}],
  alerts: {min_severity: 'warning', include_simulated: false, repeat_window_ms: 30000},
  webhook: {url: `http://127.0.0.1:${webhookPort}/hook`, timeout_ms: 3000, allow_insecure_loopback: true,
    auth_header: {name: 'Authorization', value: `Bearer local-test-${randomBytes(12).toString('hex')}`}},
  // Orígenes de la app web del PC (Vite) para que su pantalla Cebo pueda consultar el estado.
  status_api: {host: '127.0.0.1', port: 8443, allow_insecure_loopback: true,
    cors_origins: ['http://localhost:5173', 'http://127.0.0.1:5173']},
  state_dir: '../state',
}, null, 2) + '\n', {mode: 0o600});
console.log(`Configuración escrita en ${file}\nCredencial de la API de estado guardada en ${tokenFile} (no se muestra).`);
