# Evidencia del firmware Sentinel Node

## Integración del 29 de noviembre de 2026

El sketch Arduino para ESP32-S3 N16R8 registra los tres módulos y arranca en Reposo. La configuración de referencia utiliza el core oficial 3.3.12, wolfMQTT 2.2.0 y Mosquitto anónimo en una LAN autorizada. El Escudo utiliza BLE. El Sanitizador usa BLE para control y TLS para HTTPS y DoH. El Cebo publica por MQTT. [Configuración del sketch](SentinelNode/SentinelConfig.h) · [Instalación](../docs/firmware.md)

| Módulo | Resultado observado en hardware |
| --- | --- |
| Escudo | Se seleccionó una red propia y se inició la captura por BLE. En esa sesión se contaron 4515 Beacon y seis Disassociation. El registro distingue esta observación de las pruebas de cada detector. |
| Sanitizador | Un cliente navegó por la pasarela. Se comprobó el bloqueo por regla DNS, la persistencia de una regla después de un corte y la invalidación de la auditoría al perder la red externa. Tras recuperar el enlace se repitió la auditoría. |
| Cebo | Respondieron HTTP y Telnet. HTTP continuó durante la caída del broker y el nodo recuperó MQTT al restaurarlo. BLE permaneció conectado durante ese ensayo. |

El [acta de la prueba física](../docs/evidence/2026-11-29-pruebas-integracion.md) identifica teléfonos, condiciones y observaciones. La revisión de la app ensayada fue `3146d8c`. El acta identifica el firmware por su contexto de integración y carece del hash del binario grabado. Quedan por aislar la entrega al teléfono exclusivamente por MQTT, el fallo específico del resolvedor DoH y la incidencia de descubrimiento BLE del S10. Las pruebas de alertas Android documentan recepción local con el proceso disponible.

## Comprobaciones de software

En la revisión de entrega de `caaafbb` se compiló el sketch con los tres módulos habilitados. El enlazador informó 1 607 366 bytes de programa y 117 308 bytes de variables globales. Para repetir las pruebas de lógica y contratos desde la raíz, instalar las dependencias con Node 24 y `npm ci` y ejecutar:

```sh
node firmware/test/run_host.mjs
node firmware/test/escudo/run_host.mjs
node firmware/test/sanitizador/run_host.mjs
node firmware/test/cebo/run_host.mjs
npm run test:firmware
```

Las suites host ejercitan lógica, transiciones y contratos. Para calificar radio, clientes reales y cortes de alimentación, usar las observaciones del acta y registrar por separado cada nuevo ensayo.

## Registro de la primera entrega

La [evidencia original de sentinel-core-foundation](EVIDENCE-foundation.md) conserva los comandos PlatformIO, las pruebas TLS MQTT y los límites que correspondían a aquella versión.
