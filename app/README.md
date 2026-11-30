# Aplicación Sentinel Node

App real React19/Vite7/Tailwind4/Zustand5/TypeScript5, mqtt.js5 por WS y Capacitor8/BLE8 para Android. Estado, comandos y eventos pasan por los contratos AJV de `@sentinel/contracts`. No contiene respuestas de nodo simuladas ni credenciales de laboratorio. El adaptador común reconoce base v1 y módulos v2, con navegación, estado, comandos e historial comunes. La pantalla Escudo incluye catálogo, selección/captura por BLE, gráficos, incidentes y recuperación; ver [uso y pruebas](../docs/modules/app-escudo.md). Las pantallas Sanitizador/Cebo y notificaciones conservan sus encargos independientes.

## Compilar sin dispositivo

Desde la raíz, Node24.13.1/npm11.8.0:

```sh
npm ci
npm run check:contracts
npm run test:app
npm run build
npm run dev
```

Android requiere JDK21 y Android SDK36 con Build Tools36:

```sh
export ANDROID_HOME="${ANDROID_HOME:-$HOME/Android/Sdk}"
export ANDROID_SDK_ROOT="$ANDROID_HOME"
npm run android:sync
npm run android:assemble
```

En Windows usar variables/rutas de su instalación y `app\android\gradlew.bat assembleDebug` desde `app\android`. El wrapper fuente usa Gradle8.14.3; AGP8.13.0. El APK generado es `app/android/app/build/outputs/apk/debug/app-debug.apk`, ignorado; no versionarlo. También están ignorados assets web copiados por Capacitor, cachés y plugins Cordova regenerados. Versionar el resto del proyecto nativo, incluido wrapper JAR y configuración de seguridad.

**Uso de Android autorizado por el usuario.** Copiar el APK de debug al teléfono e instalarlo desde su gestor de archivos autorizando esa fuente, o usar ADB con el dispositivo seleccionado expresamente. Revisar permisos de dispositivos cercanos y abrir la app. El SDK Windows indicado por el usuario es `C:\Users\Jefry\AppData\Local\Android\Sdk`. La [guía de prueba](../docs/core-foundation-test-guide.md) describe el recorrido y el [informe integral](../docs/core-foundation-check.md) registra los resultados del emulador y del equipo físico por separado.

## Conexión LAN sin certificados

Instalar el APK en el teléfono real y preparar el [broker](../broker/README.md) sin cuentas. El firmware compatible puede buscar el broker anunciado en la LAN. Para introducir un destino manual, usar su URI TCP, por ejemplo `mqtt://192.168.1.10:1883`. El PC y el ESP32 deben poder comunicarse en una red autorizada. Una Wi-Fi con aislamiento de clientes puede impedir esta conexión.

Capacitor sirve los assets desde `http://localhost` y la app controla el nodo por BLE protegido. El transporte WS permanece disponible para integración y pruebas locales.

## Flujo BLE real (pendiente de verificación física)

1. Arrancar el ESP32 con OLED y botón configurados; mantener3 s para abrir ventana120 s. Sin OLED no debe permitirse pairing nuevo salvo el modo serie temporal explícito de pruebas P1 documentado al final.
2. Pulsar **Buscar y conectar BLE**. La app pide permisos Android, comprueba Bluetooth, filtra el UUID de servicio compartido v1/v2 y crea bond si falta. Introducir el passkey OLED en el diálogo del sistema. Firmware exige LE Secure Connections/MITM: un bond por sí solo no demuestra seguridad; comprobar nivel real en firmware al hacer el recorrido.
3. La app lee metadatos protegidos, suscribe indicaciones y solicita get_state/read_events. Escribe con respuesta y framing MTU23; no requiere negociar MTU grande. Limpia ensamblados al desconectar o tras 10 s. Con la sesión establecida, avisa si descarta una notificación inválida o incompleta y retira el aviso al recibir una notificación válida o al terminar la sesión.
4. Consultar estado y sincronizar hora UTC por BLE si se desean fechas UTC. Abrir **Configurar conectividad** en General o elegir Cebo. El diálogo ofrece **Continuar a Cebo** si el nodo ya guardó los datos, o **Pasar a Reposo** si debe detener el perfil actual para configurar. En Reposo, guardar el SSID y la contraseña de una red autorizada. En un nodo compatible sin configuración previa, la opción predeterminada es **Buscar automáticamente**. Para un nodo antiguo o un destino manual, escribir la URI `mqtt://IP-DEL-PC:1883`. La app limpia la contraseña y la URI al enviar y descarta los campos al cerrar. El firmware confirma el guardado después de validarlo y persistirlo en NVS. Ver [política de persistencia y USB](../docs/persistence-policy.md).
5. Elegir solo un perfil anunciado como disponible: la base v1 prepara recursos sin implementar detectores ni HTTP/Telnet; un nodo v2 anuncia sus capacidades y estado funcional real. Observar ACK applied y estado/revisión; accepted no significa aplicado. Escudo detiene asociación/MQTT y conserva BLE de control; su captura y detectores dependen del firmware instalado, no del botón de cambio de perfil.
6. Ante permisos denegados/Bluetooth apagado, la app muestra instrucciones de permisos/ventana/OLED; habilitarlos desde ajustes y volver a conectar. Ante interrupción, consultar estado por el canal autorizado disponible; no reenviar automáticamente órdenes vencidas ni simular éxito.

## Cebo y MQTT

Al abrir la pestaña Cebo, pedir el perfil en General o recibir un intento físico durante la sesión BLE, se abre el diálogo de conectividad. Un intento físico sin registro válido conserva el perfil actual. El usuario puede guardar la configuración y luego confirmar que desea continuar a Cebo. Cancelar cierra el diálogo y deja de esperar operaciones ya enviadas.

Cebo muestra el progreso de la búsqueda. A partir de 15 s de espera observada en pantalla, indica que el intento sigue en curso. Si el nodo informa un fallo de búsqueda automática, muestra que volverá a intentarlo. **Reintentar búsqueda MQTT** envía una orden BLE y **Introducir URI MQTT manual** abre el aprovisionamiento. Al recibir MQTT conectado se actualiza el aviso de conexión y se conservan los diagnósticos vigentes del nodo y los rechazos de órdenes. Pasar a Reposo libera la sesión MQTT activa y conserva la configuración guardada hasta que se confirme otra.

En **Cebo → Servicios**, **Copiar IP** usa la IPv4 que el ESP32 reporta en un estado vigente recibido por BLE o MQTT. **Copiar URL HTTP** aparece con el panel HTTP en ejecución y copia `http://<IPv4>/` (puerto 80). Con DHCP pendiente, Wi-Fi desconectada o sin estado vigente, la pantalla informa la condición y retira las acciones de copia. La app actualizada también acepta firmware que todavía omite la IPv4. Para actualizar una instalación, instala primero el APK nuevo y luego el firmware que reporta la IPv4. Los clientes v2 anteriores con validación estricta rechazan los estados que incluyen el campo nuevo.

El adaptador WS usado por los checks de integración conserva endpoint e ID del nodo como parámetros, por ejemplo `ws://127.0.0.1:9001/mqtt`. El estado retenido aislado se muestra antiguo. El store reconcilia la aplicación de una orden por ACK o estado y revisión, incluso si el canal cambia.

## Versiones, capacidades y uso por las pantallas

`protocol.ts` reutiliza `decodeAnyMetadata`/`decodeAnyMessage`, `makeCommand` (v1), `makeModuleCommand` (v2) y `checkModuleAckForCommand`. BLE mantiene UUID y framing compartidos. La versión de salida procede de Metadata protegida o state vivo; un retained nunca negocia versión ni confirma un comando. Se rechazan versiones desconocidas, topics/envelopes incoherentes y respuestas de otro nodo/arranque. No se cambia un ID histórico ni se convierte un evento v1 a v2.

MQTT suscribe `sentinel/v{1,2}/nodes/<id>/{state,availability,metrics,events,acks}` y publica commands en la versión negociada. Conserva negociación y mensajes históricos v1 sin ACL. **Integración:** broker anónimo TCP1883/WS9001 y topics v1/v2 ya entregados. P4 comprueba LAN física/notificaciones; no implementa cuentas/ACL. MQTT de control requiere estado vivo de Cebo y operaciones públicas; Escudo conserva BLE exclusivo.

La navegación General/Escudo/Sanitizador/Cebo usa `modeAvailable`; cada módulo muestra el estado confirmado del mismo arranque y sus capacidades. Un nodo v1 conserva los controles de recursos de base, sin presentar módulos v2 como funcionales. Un módulo ausente queda no disponible. La pantalla Escudo ya implementa su catálogo, gráficos y controles. Sanitizador y Cebo conservan sus entregas específicas de P4.

La app habilita la activación de Cebo cuando el estado v2 en vivo confirma que el nodo tiene conectividad aprovisionada. **MQTT en nodo** muestra por separado la conexión al broker.

Para esas pantallas, reutilizar `send(NodeRequest, canal?)`, `recover`, `nodeStore` y `eventSummary`. `send` selecciona el codec y revisa capacidades y canal. Devolver un ID indica entrega pendiente. Las operaciones `escudo.*`, `sanitizador.*`, `configure_connectivity`, `set_time` y `cebo.retry_mqtt` requieren BLE protegido. El estado mantiene solo correlación pública y excluye los argumentos de configuraciones privadas. Los resultados ACK tipados se correlacionan con la operación original. Solo `kind:events` completa una página. Métricas de arranques anteriores no reemplazan las actuales.

## Historial y pruebas

IndexedDB conserva256 eventos/nodo, deduplica `(device_id,message_id)`, guarda cursor de páginas completadas y discontinuidad persistente. Eventos en vivo no adelantan cursor; una página incompleta conserva cursor anterior y puede repetirse con ID nuevo. Replay se pagina8; las páginas siguientes solo se piden después de escribir los eventos recibidos. Un gap reportado admite huecos internos de slots inválidos; se exige recibir el evento de cursor final antes de avanzar. Sin gap se comprueba continuidad completa. Dispositivo conserva64 registros; no hay historial ilimitado.

```sh
npm run check:contracts
npm run test:app
# Con Vite activo en otra terminal:
npm exec -w app -- playwright install chromium
npm run check:browser -w app
# Con el broker local preparado y accesible:
npm run check:mqtt -w app
npm run check:browser:mqtt -w app
```

Los tests focalizados comprueban negociación, retención/boot/revisión, ACK rechazados o de tipo incorrecto, pérdida de transporte, páginas incompletas, historial v1/v2 de tres módulos y limpieza de credenciales de sesión. Chromium comprueba UI inicial, diagnóstico BLE web, navegación v2 y rechazo sin cambio optimista con fixtures de prueba, responsive e IndexedDB real tras recarga. WS comprueba el adaptador anónimo y la entrega de comandos contra Mosquitto real; usa un comando de prueba sin ESP32 y no acredita aplicación en placa. [evidence.md](evidence.md) conserva la evidencia de la base; la [verificación de app v2](../openspec/changes/archive/2026-11-12-sentinel-app-protocolo-v2/verification.md) registra este incremento y sus pruebas físicas pendientes. API de transporte/formatos exactos en [contracts/README.md](../contracts/README.md). Los fixtures solo existen en tests; nunca alimentan la UI de producto.

## Pantalla Escudo y pruebas de protocolo

El APK normal contiene catálogo, selección/captura, gráficos e incidentes del Escudo. No hay panel Diagnóstico P1 ni flag para habilitarlo. Sigue la [guía de pantalla](../docs/modules/app-escudo.md); para usar la ESP32 sin OLED se conserva la salida serie del firmware descrita en la [guía P1](../docs/guia-pruebas-persona-1.md).

Las pruebas negativas de boot, revisión, caducidad, reentrega y deduplicación se ejecutan en las suites de contratos, firmware y app. No se envían sobres deliberadamente incorrectos desde la interfaz de producto.
