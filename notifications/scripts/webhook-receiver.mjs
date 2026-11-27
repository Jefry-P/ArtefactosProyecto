#!/usr/bin/env node
// Receptor de webhook SOLO PARA PRUEBAS LOCALES. Imprime cada alerta que llega
// (sin mostrar la cabecera de autenticación) y marca las repetidas del mismo
// event_id. Se puede «romper» y «reparar» mientras corre para probar los
// reintentos del componente:
//
//   node scripts/webhook-receiver.mjs [--port 9099]
//   down    → responde 503 (destino caído)
//   up      → responde 200 (destino recuperado)
//   salir   → termina
import http from 'node:http';
import {createInterface} from 'node:readline';

const portIndex = process.argv.indexOf('--port');
const port = portIndex > 0 ? Number(process.argv[portIndex + 1]) : 9099;
if (!Number.isInteger(port) || port < 1 || port > 65535) {
  console.error('Puerto inválido. Uso: node scripts/webhook-receiver.mjs [--port 9099]');
  process.exit(1);
}

let mode = 'up';
let received = 0;
const seen = new Map(); // event_id → veces que llegó
const clock = () => new Date().toLocaleTimeString('es', {hour12: false});

const server = http.createServer((req, res) => {
  const chunks = [];
  let size = 0;
  req.on('data', chunk => {
    size += chunk.length;
    if (size <= 16384) chunks.push(chunk);
  });
  req.on('end', () => {
    let alert = null;
    try { alert = JSON.parse(Buffer.concat(chunks).toString('utf8')); } catch { /* se informa abajo */ }
    const status = mode === 'up' ? 200 : 503;
    if (req.method !== 'POST' || !alert || typeof alert !== 'object') {
      console.log(`[${clock()}] petición no esperada (${req.method} ${req.url}) → 400`);
      res.writeHead(400).end();
      return;
    }
    const d = alert.details ?? {};
    const times = (seen.get(alert.event_id) ?? 0) + (status === 200 ? 1 : 0);
    if (status === 200) seen.set(alert.event_id, times);
    if (status === 200) received++;
    console.log(`[${clock()}] ${status === 200 ? 'ALERTA' : 'RECHAZADA'} ${alert.severity ?? '?'} · ${alert.event_id}` +
      ` · ${d.protocol ?? '?'} ${d.interaction ?? '?'} desde ${d.source_ipv4 ?? '?'} · count=${d.count ?? '?'}` +
      ` · intento=${req.headers['x-sentinel-attempt'] ?? '?'} · auth=${req.headers.authorization ? 'sí' : 'no'}` +
      ` → ${status}${times > 1 ? '  ⚠ REPETIDA (mismo event_id)' : ''}`);
    res.writeHead(status, {'content-type': 'application/json'}).end('{}');
  });
});

server.listen(port, '127.0.0.1', () => {
  console.log(`Receptor de webhook en http://127.0.0.1:${port}/hook  (responde 200). Comandos: down | up | salir`);
});

createInterface({input: process.stdin}).on('line', line => {
  const command = line.trim().toLowerCase();
  if (command === 'down') { mode = 'down'; console.log('→ destino CAÍDO: responderé 503'); }
  else if (command === 'up') { mode = 'up'; console.log('→ destino RECUPERADO: responderé 200'); }
  else if (command === 'salir' || command === 'exit') {
    console.log(`Alertas aceptadas: ${received}; distintas: ${seen.size}`);
    server.close();
    process.exit(0);
  } else if (command) console.log('Comandos: down | up | salir');
});
