# Sentinel Node

**Acuerdo vigente (2026-11-17):** [MQTT anónimo, entrega P1 y reparto actualizado](docs/mvp-policy.md). Sin TLS/cuentas/roles/ACL MQTT; BLE y HTTPS/DoH conservan sus protecciones. Evidencia histórica no sustituye las pruebas físicas pendientes.

Sistema modular de seguridad de redes para **ESP32-S3-DevKitC-1 N16R8**, broker Eclipse Mosquitto en Docker y aplicación React/Capacitor Android. Un supervisor permite ejecutar un único modo a la vez: Escudo Pasivo, Auditor/Sanitizador o Cebo de Red Local. Solo se utiliza en redes propias o autorizadas.

**Para empezar:** [mini setup Windows: Arduino IDE, Mosquitto y app](docs/mini-setup.md).

## Estado actual

El firmware Arduino registra **Escudo, Sanitizador y Cebo** y arranca en Reposo. En hardware se observó captura pasiva por BLE, navegación y filtrado DNS desde un cliente del Sanitizador, servicios HTTP/Telnet del Cebo y reconexión del nodo al restaurar Mosquitto. La [evidencia del firmware](firmware/EVIDENCE.md) distingue las pruebas host de los resultados físicos y enlaza el acta del equipo.

La app Android controla el nodo por BLE. Incluye las vistas de los tres modos y avisos locales con el proceso disponible. En esta entrega faltan los controles para aprovisionar AP y DoH desde una placa limpia, la conexión WS desde la interfaz del APK y la integración de webhooks y push con la app cerrada. Escudo funciona sin broker. Para probar el recorrido de Escudo sin OLED, la [guía P1](docs/guia-pruebas-persona-1.md) explica cómo mostrar el código temporal por serie con el botón físico.

## Preparar y probar el firmware

El flujo diario utiliza **Arduino IDE Windows**, core oficial **ESP32 3.3.12**, C/C++ y FreeRTOS. Biblioteca externa: **wolfMQTT 2.2.0**; TCP usa NetworkClient del core oficial, sin ESP_SSLClient. No requiere reconstruir un SDK, PlatformIO ni ejecutar generadores del proyecto antes de cada compilación.

1. Seguir la [instalación inicial](docs/firmware.md#instalación-inicial): instalar el core oficial, cerrar el IDE y ejecutar una vez por equipo:

   ```powershell
   .\firmware\arduino\install-wolfmqtt.ps1
   .\firmware\arduino\install-board-config.ps1
   ```

2. Abrir [SentinelNode.ino](firmware/SentinelNode/SentinelNode.ino). Seleccionar **ESP32S3 Dev Module**, flash **16MB**, **QIO 80MHz**, **OPI PSRAM** y **Sentinel standard USB (4MiB factory, no OTA)**.
3. Seguir el [cableado y las pruebas de Persona 1](docs/guia-pruebas-persona-1.md). El botón físico sigue siendo necesario; la guía explica OLED o monitor serie temporal para mostrar el código BLE.
4. Para la **primera carga con la tabla nueva**, seleccionar **Erase All Flash Before Sketch Upload: Enabled**, identificar el COM real y subir. Se pierden los datos anteriores: emparejar y configurar de nuevo. Después volver a Disabled si no se solicita borrado completo; ninguna actualización USB garantiza conservar datos.

Identidad, vínculos BLE, configuración aceptada, objetivo del Escudo e historial confirmado deben conservarse durante el uso normal, reinicios y cortes. Se permite reinicializarlos al reinstalar/actualizar por USB, sin migración entre versiones. Ver [política de persistencia y protecciones restantes](docs/persistence-policy.md). No se almacenan secretos en Git, logs, eventos o estado público ni se promete cifrado físico de flash.

## Preparar la app, contratos y broker

Node **24.13.1**, npm **11.8.0**, JDK21 y Android SDK36 para la app. Arduino IDE es el flujo de firmware; Node y WSL no son requisitos para compilarlo o subirlo. Node también ofrece mantenimiento opcional del firmware mediante `npm run test:firmware` y `npm run test:escudo`. Para preparar app y contratos, desde la raíz:

```sh
nvm use
npm ci
npm run check:contracts
npm run test:app
npm run build
npm run dev
```

Workspaces npm privados: `app/` y `contracts/`, un solo `package-lock.json`. `firmware/` y `broker/` son independientes; `simulator/` publica eventos de prueba identificados como simulados.

`npm run dev` abre la app web. El flujo BLE de esta implementación se prueba con la app **Android**; consultar [compilación del APK, permisos y acceso LAN](app/README.md). Para Mosquitto, seguir [preparación y ejecución del broker](broker/README.md): arrancar Compose directamente, sin cuentas. Un teléfono o ESP32 usa la IP LAN del PC sin certificados ni cambios de router; `localhost` en el teléfono no apunta a la computadora. Los resultados físicos están en el [acta de integración](docs/evidence/2026-11-29-pruebas-integracion.md).

## Documentación y reparto

- [Desarrollo y scripts](docs/development.md)
- [Contratos v1, ejemplos y API](contracts/README.md)
- [Aplicación, Android y acceso LAN](app/README.md)
- [Firmware, cableado, build/upload/monitor](docs/firmware.md)
- [Broker local y acceso LAN anónimo](broker/README.md)
- [Conectividad BLE y MQTT del nodo](docs/connectivity.md)
- [Evidencia de app y contratos](app/evidence.md)
- [Comprobación integral](docs/core-foundation-check.md)
- [Guía de prueba con ESP32 y Android](docs/core-foundation-test-guide.md)
- [Reparto para cuatro integrantes: 23 cambios y encargos individuales](docs/encargos/README.md)
- [Comparación con el PDF: alcance, adaptaciones y alertas recientes en OLED](docs/pdf-scope-comparison.md)
- [Brief](docs/brief.md), [arquitectura](docs/architecture.md), [decisiones](docs/technical-decisions.md), [roadmap](docs/roadmap.md) y [contribución](CONTRIBUTING.md)

Integrar cambios mediante PR hacia la rama de integración acordada (`develop` en esta entrega), con revisión de otro integrante. `main` conserva la versión estable. Versionar OpenSpec junto con el código y mantener pendientes las comprobaciones que no se hayan realizado; ver [CONTRIBUTING.md](CONTRIBUTING.md).
