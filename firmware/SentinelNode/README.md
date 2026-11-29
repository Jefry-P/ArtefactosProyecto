# SentinelNode con Arduino IDE Windows

**MQTT vigente** usa TCP1883/WS9001 anónimos en LAN de confianza. [Cambio y verificación](../../openspec/changes/sentinel-mqtt-mvp-lan/verification.md).


Aplicar la [política vigente de persistencia y USB](../../docs/persistence-policy.md): primera carga de la nueva tabla con **Erase All Flash Before Sketch Upload: Enabled** desde el IDE; pérdida de datos anteriores y nuevo emparejamiento/configuración, sin migración. Después volver a Disabled si no se solicita borrado total; USB no garantiza conservación. Reinicios/cortes normales sí deben conservar datos confirmados. El estado del build final se registra en la [verificación vigente](../../openspec/changes/sentinel-mvp-standard-persistence/verification.md); las pruebas físicas siguen pendientes y los logs anteriores son históricos.

Abrir `SentinelNode.ino` en Arduino IDE 2.3.10. Usar **esp32 de Espressif Systems 3.3.12**, placa **ESP32S3 Dev Module**, Flash Size **16MB**, Flash Mode **QIO 80MHz**, PSRAM **OPI PSRAM** y Partition Scheme **Sentinel standard USB (4MiB factory, no OTA)**. El SDK distribuido es IDF5.5.5; no hace falta reconstruirlo ni instalar el paquete Sentinel anterior.

## Preparación una vez por equipo

1. Instalar el core oficial indicado mediante Boards Manager. Conservar otras placas/instalaciones.
2. Cerrar Arduino IDE. Desde PowerShell en la raiz del repositorio ejecutar:

   ```powershell
   .\firmware\arduino\install-wolfmqtt.ps1
   .\firmware\arduino\install-board-config.ps1
   ```

3. Reiniciar el IDE y seleccionar la opcion de particiones indicada arriba. Los scripts detectan las rutas del IDE; admiten `-SketchbookPath` o `-ArduinoDataPath` y `-WhatIf`. El instalador wolfMQTT admite `-ArchivePath` para el ZIP original ya descargado. Ver [instalacion y recuperacion](../../docs/firmware.md#instalación-inicial).

La preparacion es inicial, sin administrador: descarga original2.2.0 verificada por SHA256, estructura Arduino y tres archivos personalizados. No instala wolfSSL. Si el destino ya es correcto no escribe ni descarga; si cambia la biblioteca, conserva la anterior fuera de libraries en Sketchbook/.sentinel-backups. La configuracion respalda boards.local y mantiene cuatro claves, elimina cinco overrides Sentinel obsoletos de carga/exportación y conserva opciones ajenas, respaldo e idempotencia. No se reemplaza el core ni se reconstruye un SDK. Versiones/hashes y soporte fuente en ../arduino; proveedores y binarios permanecen fuera de Git.

## Compilar y preparar carga

Usar **Verify** y después **Upload** solo al identificar una placa real. No elegir un COM Bluetooth por su número; el borrado inicial se hace únicamente en la carga limpia indicada. Desde el CLI nativo del IDE, con las dependencias y opción ya instaladas:

```powershell
& "$env:LOCALAPPDATA/Programs/Arduino IDE/resources/app/lib/backend/resources/arduino-cli.exe" compile --fqbn esp32:esp32:esp32s3:FlashSize=16M,FlashMode=qio,PSRAM=opi,PartitionScheme=sentinel firmware/SentinelNode
```

Cada Verify/Upload usa las recetas estándar de Arduino y las herramientas internas del IDE, sin ejecutar Python/generadores propios del proyecto ni pasos manuales por compilación. `src/sentinel/v2_validator.h` es una fuente local comprobada contra los contratos por las pruebas del repositorio. Arduino descubre recursivamente los `.cpp` bajo `src`; no incluir otros `.cpp` ni copiar los módulos a `libraries`.

La tabla reserva `otadata`0xe000/0x2000, factory0x10000/4MiB, NVS0x410000/24KiB y `event_log`0x416000/256KiB. No hay partición PHY separada ni OTA funcional. Arduino carga también `boot_app0` en la región reservada y permite exportación estándar; `merged.bin` es imagen de inicialización sin garantía de preservar datos. Usar directorio de build nuevo y no reutilizar exportaciones de otra tabla. El wrapper NVS sigue justificándose por evitar autoerase antes de setup en reinicios normales, no por continuidad entre versiones.

El adaptador NVS guarda el resultado real de la primera inicialización del core. Evita su borrado/reintento automático ante NO_FREE_PAGES o NEW_VERSION_FOUND; el runtime recibe el error real y detiene identidad antes de BLE/modos. No formatea ni anuncia persistencia sana cuando falla.

## Transportes y recuperación de vínculos

El gestor central conserva Wi-Fi/netifs, captura pasiva, NAPT prestado al Sanitizador y exclusión de radio; ningún módulo usa `WiFi.begin()` ni otro host BLE/journal. MQTT5 usa wolfMQTT con una tarea y outbox acotados; DNS/TCP y ACK del broker no bloquean el supervisor. La transición conserva el propietario anterior hasta confirmar el cierre de la sesión del worker, dentro del plazo existente. Se conservan sesión limpia/expiry0, QoS, LWT offline, RETAIN y rechazo de órdenes retenidas, identificadores y reconexión. Si se intenta reprovisionar mientras el worker mantiene una sesión, se responde `busy` sin detener ni cambiar credenciales/red/propietario; pasar explícitamente a Idle, esperar su confirmación y repetir la configuración.

MQTT usa `NetworkClient` oficial con TCP anónimo en una red de confianza autorizada. En BLE v2, enviar `ssid` y `wifi_password` para activar el descubrimiento automático o agregar una URI válida como `mqtt://192.0.2.10:1883` para seleccionar el destino manual. El registro NVS v4 conserva la configuración entre reinicios y el firmware lee los registros v3 anteriores como manuales. La URI descubierta es temporal. HTTPS/DoH del Sanitizador mantiene la validación de certificados.

Cebo inicia el descubrimiento al obtener IPv4, incluso si se entra por el botón sin teléfono. Cada consulta PTR de `_mqtt._tcp.local.` usa la API asíncrona de Espressif, con una ventana de dos segundos y un máximo de 16 resultados. Se requiere un único anuncio válido de la interfaz STA, con TXT `sentinel=1`, puerto y dirección IPv4. Si se cancela por cambio de modo, red o reintento, se descarta el resultado y la consulta del SDK se libera al terminar, mientras el supervisor sigue atendiendo BLE y las transiciones. [API mDNS de Espressif](https://docs.espressif.com/projects/esp-protocols/mdns/docs/latest/en/index.html).

El estado v2 informa `mqtt_discovery`. `found` indica que se seleccionó un destino y `transport.mqtt=connected` requiere CONNACK y SUBACK satisfactorios. `failed` indica que faltó un anuncio válido, hubo ambigüedad o falló la sesión. El nodo reintenta con espera creciente de 1 a 30 segundos. `cebo.retry_mqtt` por BLE con `args: {}` adelanta el siguiente intento sin escribir en NVS. Si la red filtra multicast, se puede usar la URI manual. [Contrato de integración](../../openspec/changes/sentinel-mqtt-descubrimiento-local/design.md).


BLE conserva ventana física, passkey en OLED, MITM, Secure Connections obligatorias, claves de16bytes y un único cliente activo. Permite **tres teléfonos recordados**, aprobado por el usuario; la capacidad compilada del core es3. La presencia de legacy en el SDK no habilita su uso: se configuran SC-only/nivel4 en runtime y se comprueban los bonds antes de iniciar el host.

**Si había cuatro vínculos o datos incompatibles:** el preflight abre `nimble_bond` solo para lectura y detiene BLE antes de la restauración/escritura. No omite el cuarto, no lo sobrescribe ni expulsa teléfonos. El estado BLE permanece `stopped` y la consola informa incompatibilidad preservada. Conservar una copia de la flash/NVS y el firmware anterior para una decisión explícita de recuperación; no borrar ni volver a emparejar sobre esos datos como solución automática. Tres bonds solo se reutilizan si sus formatos y parámetros SC/MITM/16bytes son compatibles; un formato desconocido o fallo de lectura también detiene BLE conservando bytes.

## Módulos y comprobación

`src/sentinel_api/include/module_api.hpp` conserva la API compartida. Los módulos incluyen rutas relativas a esa API y reciben recursos mediante `ModuleContext`; se mantienen `init/start/request_stop/stopped/handle/tick/snapshot` y las factories `sentinel_escudo_module`, `sentinel_sanitizador_module`, `sentinel_cebo_module`. Escudo está habilitado; Sanitizador y Cebo siguen deshabilitados hasta existir sus implementaciones reales. Habilitar un flag sin factory provoca error de enlace.

Pruebas portables desde la raíz, con Node24, cc/c++, runtime OpenSSL para digest y tar:

```sh
npm run test:firmware
npm run test:escudo
```

La evidencia del build oficial completo y las limitaciones físicas se registra en [verification.md](../../openspec/changes/sentinel-arduino-dependencies/verification.md). Un build o una prueba host no acredita upload, radio, pairing Android, MQTT/TCP en ESP32, OLED, botón ni persistencia física. Solo probar redes propias/autorizadas; configurar credenciales por BLE protegido y no incluirlas en fuentes, logs o ejemplos.

## Pruebas sin OLED

El usuario autoriza un display temporal por UART0: `SENTINEL_SERIAL_TEST_DISPLAY=1` en `SentinelConfig.h`, USB CDC On Boot Disabled, conector USB-UART y monitor a 115200 abierto antes de emparejar. El botón sigue abriendo la ventana física de 120 s; las seis cifras temporales aparecen como `[P1 PAIR CODE]`. No registrar ni publicar ese código. No cambian SC/MITM/cifrado, bonds ni persistencia. La ausencia de OLED sigue siendo real en el estado. UART confirma aceptación por el driver, no lectura humana.

Por defecto la opción vale `0`: conserva OLED y no muestra código por serie. Restaurar ese valor y probar la pantalla cuando esté disponible. El contador temporal `[P1 CAPTURE] detector_input_total` acredita pasos reales a detectores, sin tramas crudas ni ataques simulados. [Guía completa P1 y APK diagnóstico](../../docs/guia-pruebas-persona-1.md).

Con el mismo flag habilitado, buscar `[P1 MQTT]` en UART0 si MQTT entra en error desde Cebo. Cada intento fallido de inicio o conexión puede emitir una línea con la etapa (`discovery`, `uri`, `alloc_impl`, `alloc_buffers`, `alloc_queue`, `task_create`, `wolfmqtt_init`, `resolve`, `tcp`, `connect` o `subscribe`) y su código. Por ejemplo, `[P1 MQTT] stage=tcp code=-8` indica que falló la apertura TCP, mientras que `[P1 MQTT] stage=connect code=-7` indica que la conexión TCP se abrió y la negociación MQTT agotó el plazo. En `resolve` y `tcp`, `-8` es el código de red MQTT para una operación que devolvió fallo sin más detalle.

Un fallo de asignación agrega `internal_largest=<bytes>`, el tamaño del bloque contiguo más grande del heap interno de 8 bits en ese instante. Por ejemplo, `[P1 MQTT] stage=alloc_queue code=257 internal_largest=12345`. La cola de 14 publicaciones y los buffers de MQTT se reservan en PSRAM OPI. Para esas reservas, `internal_largest` mide la RAM interna disponible, no la PSRAM. El diagnóstico imprime únicamente la etapa, el código y esa medida cuando corresponde.

La pila de 8192 bytes y el bloque de control de la tarea MQTT tienen almacenamiento estático interno. Al cerrar la sesión la tarea queda bloqueada hasta la siguiente solicitud. La cola de salida BLE conserva sus 12 mensajes en PSRAM para dejar margen a las pilas internas y a la radio.
