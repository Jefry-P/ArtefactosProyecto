## Why
Una IP del PC que cambia obliga a reaprovisionar el nodo. El usuario aprobó el descubrimiento desde la ESP32 al entrar en Cebo, también mediante el botón físico.

## What Changes
- Ofrecer descubrimiento local de Mosquitto y mantener la URI manual.
- Anunciar el servicio del laboratorio y mostrar progreso, fallo y recuperación en la app.

## Capabilities
### Modified Capabilities
- `device-connectivity`: configuración BLE y conexión MQTT en Cebo.

## Impact
Broker, firmware, contrato v2, simuladores y app. Una LAN que filtra multicast requiere entrada manual.
