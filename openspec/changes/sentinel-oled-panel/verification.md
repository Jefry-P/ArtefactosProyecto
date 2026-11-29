# Verificación del panel OLED

Base `origin/develop` en `cecc76c39a624b847d6f74ea922a20c163736cff`. Rama `feat/sentinel-oled-panel`.

## Comprobación de software

- `npm run test:firmware` pasó con Node 24. Incluye las vistas OLED, ausencias frente a valores cero, errores de enlace, prioridad frente a alertas, rechazo de confirmación BLE tardía o de otra sesión, gestos de botón y 71 fixtures v2 cruzados con el codec. El journal se probó con escritura fallida, eventos informativos, simulados y administrativos, recuperación circular, UTC, edad del arranque actual y hora desconocida tras reinicio.
- La regresión falló con la vista anterior y pasó con los avisos de reintento para Wi-Fi, descubrimiento y MQTT. También comprobó la recuperación de ambos enlaces, el retiro de un aviso de reintento manual al volver MQTT y la conservación de un fallo de servicio vigente.
- La suite OLED comprobó una IPv4 de 15 caracteres completa, su presencia durante la búsqueda y conexión MQTT y la prioridad de diagnósticos, emparejamiento y alertas. Con dobles del SDK, la suite de conectividad comprobó el cuadro de OLED y el estado v2 antes de obtener una concesión DHCP, al cambiarla, al perderla y al adquirir otra.
- `npm run test:escudo`, `node firmware/test/cebo/run_host.mjs` y `node firmware/test/cebo/check_contracts.mjs` pasaron. Las pruebas usan hooks, dobles de SDK y fixtures, según la suite.
- `node firmware/test/arduino_build_test.mjs` pasó los preprocesados del core, selección de módulos y configuración MQTT.
- `openspec validate sentinel-oled-panel --strict`, `openspec validate sentinel-integracion-tres-modos --strict` y `git diff --check` pasaron.

## Compilación oficial

Arduino CLI 1.5.1 nativo de Arduino IDE Windows con core oficial ESP32 3.3.12, ESP-IDF 5.5.5, wolfMQTT 2.2.0 en un sketchbook aislado y la partición Sentinel instalada según la [guía de firmware](../../../docs/firmware.md). FQBN `esp32:esp32:esp32s3:FlashSize=16M,FlashMode=qio,PSRAM=opi,PartitionScheme=sentinel`. La copia Windows conserva Cebo habilitado para pruebas. La variante Escudo usa `--build-property compiler.cpp.extra_flags=-DSENTINEL_MODULE_CEBO=0` para reproducir la selección de módulos de `develop`.

| Variante | Resultado | Imagen | Variables globales |
| --- | --- | ---: | ---: |
| Escudo | PASS, exit 0 | 1 297 902 B | 110 148 B |
| Escudo + Cebo | PASS, exit 0 | 1 351 110 B | 114 564 B |

Ruta absoluta del sketch en este checkout.

```text
/home/jefry/orca/workspaces/ArtefactosProyecto/sentinel-oled-panel/firmware/SentinelNode/SentinelNode.ino
```

PowerShell confirmó acceso al mismo sketch con `Test-Path`.

```text
\\wsl.localhost\Ubuntu\home\jefry\orca\workspaces\ArtefactosProyecto\sentinel-oled-panel\firmware\SentinelNode\SentinelNode.ino
```

La compilación usa la copia nativa de Windows que puede abrir Arduino IDE. Una comparación recursiva confirmó que coincide con el sketch del checkout.

```text
C:\Users\Jefry\Documents\Arduino\Sentinel-OLED\SentinelNode\SentinelNode.ino
```

## Alcance del PR OLED

El PR se compara con `origin/develop`. La guía `broker/README.md` añade 29 líneas y coincide con el bloque del checkout `p3-prueba-integral-apk`. El cambio de activación de Cebo ya está en el [PR #20](https://github.com/Jefry-P/ArtefactosProyecto/pull/20). Sus tres diferencias locales corresponden a `docs/modules/cebo-http.md`, `firmware/SentinelNode/SentinelConfig.h` y `firmware/test/check_config.mjs`. Excluir esos archivos al preparar el PR OLED.

## Aceptación física pendiente

- Validar lectura de cuatro líneas, cableado SSD1306, cambio con botón corto, reposo por comando, apertura BLE con botón largo y retorno de la pantalla tras confirmar, desconectar o vencer la ventana. Probar ausencia y fallo de la OLED, con el modo serie de pruebas apagado para el recorrido habitual.
- Comprobar en placa Escudo y Cebo, diagnósticos de configuración, pérdida de WiFi y broker y recuperación de la última alerta tras reiniciar sin grabar. En Cebo, comprobar la IPv4 STA con un broker aún en búsqueda y al cambiar o perder la concesión DHCP. Durante operación sin teléfono comprobar la consulta periódica, la alerta temporal y la continuidad de captura y servicios.
- Completar el recorrido de Sanitizador cuando se integre su módulo. En esta base solo está su contrato y se comprobó el formateo por host con el estado de pasarela, enlace, clientes disponibles y error DoH.

No se grabó ninguna placa. Las tareas 1.3 y 1.5 del [plan de integración](../sentinel-integracion-tres-modos/tasks.md) conservan su aceptación física.
