# Simulador de nodo para pruebas sin hardware

Este directorio contiene un **nodo simulado**. No es firmware, no ejecuta captura, auditoría, NAT ni honeypots reales, y no demuestra nada sobre la placa. Sirve para probar la app y el broker cuando no hay ESP32.

- Todos los eventos que emite llevan `origin: "simulated"`.
- Reutiliza `app/src/features/demo/simulatedNode.ts`, el mismo nodo en memoria del modo demostración de la app. Cumple los mismos contratos v2 (`contracts/`), incluidas la admisión de órdenes, los ACK y el diario de eventos.
- Simula Reposo, Sanitizador y Cebo. **Escudo no está simulado** y se rechaza con `not_implemented`.

## `mqtt-node.ts`: nodo en modo Cebo por MQTT

Según el contrato, solo un nodo en perfil Cebo se controla por MQTT; por eso el simulador arranca ya en Cebo, con Wi-Fi y broker conectados. Publica:

| Topic (`sentinel/v2/nodes/<id>/…`) | Contenido | QoS | Retenido |
| --- | --- | --- | --- |
| `availability` | `online` / `offline` (último deseo) | 1 | sí |
| `state` | estado del nodo, al conectar, en cada cambio y cada 5 s (como el firmware real) | 1 | sí |
| `metrics` | contadores de Cebo cada 2 s | 0 | no |
| `events` | interacciones de Cebo (conexión, intentos de autenticación) | 1 | no |
| `acks` | respuestas a órdenes | 1 | no |

Escucha órdenes en `commands`. Las órdenes retenidas se ignoran. Las operaciones solo BLE (`sanitizador.*`, `set_time`, `configure_connectivity`) se rechazan por MQTT con `unauthorized`. Si una orden `set_mode` saca al nodo de Cebo, el simulador cierra el canal MQTT, como haría un nodo real; hay que reiniciarlo para volver.

### Ejecución (desde la raíz del repositorio)

```sh
docker compose -f broker/compose.yaml up -d
npm run build
node --import tsx simulator/mqtt-node.ts
```

Opciones: `--broker mqtt://IP:1883` y `--device ID` (por defecto `mqtt://localhost:1883` y `sentinel-demo`). Para detenerlo: `Ctrl+C`.

### Comprobar que publica, sin instalar nada más

```sh
docker compose -f broker/compose.yaml exec mosquitto mosquitto_sub -t "sentinel/v2/nodes/#" -v -C 6
```

### Conectar la app

En la tarjeta **MQTT sobre WS**: dirección `ws://IP-DEL-PC:9001/mqtt` e ID de nodo `sentinel-demo`. Desde el navegador del mismo PC sirve `ws://localhost:9001/mqtt`; desde el teléfono hay que usar la IP del PC en la red local.

## Límites

- Broker anónimo y sin cifrado: solo LAN de confianza (ver `broker/README.md`). No exponerlo a Internet.
- Los números y las IP (`192.0.2.x`) son inventados.
- Un simulador no sustituye las pruebas con la placa real ni con el firmware de los demás módulos.
