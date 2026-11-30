# Configuración del Sanitizador desde Android

Incremento de P4: formularios AP/DoH y confirmación de configuración upstream. Reutiliza el contrato v2 y `runCommand`; no modifica firmware, contratos ni la configuración que ya guarda la placa.

## Uso

1. Conectar el nodo por BLE protegido y activar Sanitizador desde General.
2. Configurar Red externa con una Wi-Fi propia de 2.4 GHz. Coco es un ejemplo, no un requisito. Esperar Conectada.
3. Con pasarela detenida, completar Punto de acceso: SSID, contraseña propia, IPv4 privada de host y máscara /16–/30. Ejemplo ficticio: 192.168.150.1 / 255.255.255.0. Usar una subred distinta de la red externa; el nodo comprueba conflictos. Los ejemplos son placeholders, no valores enviados automáticamente.
4. Guardar y esperar la confirmación del nodo. La contraseña desaparece del campo al enviar y no se incluye en el historial de órdenes. Error o tiempo de espera no significa guardado.
5. Configurar la URL HTTPS del resolver y su CA pública PEM. No pegar claves privadas. Endpoint hasta 256 caracteres, CA hasta 1536, mensaje completo hasta 2048 bytes según el codec existente. El nodo valida el certificado real. Guardar no acredita que DoH esté operativo.
6. Sincronizar hora por BLE desde General si procede y ejecutar auditoría. Revisar DNS, HTTPS y portal; no interpretar No concluyente como éxito.
7. Iniciar pasarela, conectar el cliente al AP, desactivar datos móviles del cliente y verificar navegación, métricas, reglas y eventos.

Los formularios AP/DoH requieren BLE, estado vigente, fase ready y pasarela detenida. DoH admite cambios en marcha en firmware, pero esta UI pide detenerla para evitar cambios de configuración durante la demo. Los campos no recuperan ni exponen contraseñas previas. Las entradas se limpian al cambiar nodo/arranque/enlace BLE. No hay garantía de sobreescritura física de strings en JavaScript.

## Conexión de la propia app a MQTT

En Cebo, usar MQTT de la app con `ws://IP-ACTUAL-DEL-PC:9001/mqtt`. Seleccionar el nodo por BLE primero; se conserva su ID y se reutiliza el transporte existente, sin cuentas ni credenciales en URL. Puerto 1883 y URI mqtt:// corresponden al nodo, no al WebSocket del APK. Conectar al broker confirma la sesión de la app; no confirma presencia ni publicación del nodo. La app conserva el endpoint solo en memoria mediante el controlador existente y permite desconectar/reintentar. La deduplicación y recuperación siguen a cargo del controlador/journal.

## Prueba física pendiente de este incremento

- Instalar el APK real nuevo; no requiere subir firmware por estos cambios.
- Guardar AP y DoH propios, observar confirmación y comprobar navegación real; comprobar rechazo por subred incompatible y que se conserva la configuración anterior.
- Cambiar la red externa y repetir auditoría/navegación.
- Conectar MQTT de la app, desconectar BLE, producir un acceso HTTP benigno y comprobar su evento nuevo. Reconectar BLE y verificar que no se duplica.
- Cortar/restaurar el broker y comprobar error/reintento de la app, manteniendo distinguido el estado MQTT del nodo.
- Comprobar legibilidad y entrada de certificado/contraseña en el S21.
- Configuración desde cero: usar una placa de pruebas sin configuración o preparar un reinicio autorizado y respaldado con su responsable; no borrar NVS de la placa actual automáticamente.

## Validación y límites

La evidencia anterior de hardware no valida este APK nuevo. Las pruebas de lógica y build se registran en la entrega. La comprobación visual de navegador y la compilación Android se ejecutarán en el equipo Windows si el entorno de desarrollo no tiene Chromium/SDK.

Push con app cerrada y webhooks quedan fuera de este incremento: el ZIP de develop no incluye el servidor de feat/sentinel-alertas-push-servidor. No se sustituyen por notificaciones locales ni se declaran terminados. Falta revisar esa rama y las dependencias reales de P3 antes de integrar.

### Resultados en entorno de desarrollo

- Tests app: 111/111 PASS, incluidos límites AP/DoH y espera/rechazo/pérdida BLE de runCommand.
- Build TypeScript/Vite: PASS; aviso existente de tamaño de bundle.
- Contratos: 161/162 con los fixtures HTTP CRLF del ZIP; 162/162 al convertirlos temporalmente a LF. Se restauraron los bytes originales; no se incluyen cambios de contratos en esta entrega.
- Navegador: no ejecutado; Chromium no estaba disponible y su descarga fue rechazada con HTTP 403. Se incluye check reproducible, aún pendiente.
- Android y hardware: pendientes; no se generó APK validado en este entorno.

Check visual pendiente: arrancar Vite desde app con `VITE_SENTINEL_DEMO=1 ../node_modules/.bin/vite --host 127.0.0.1 --port 5173`; en otra terminal, ejecutar desde raíz `node app/checks/configuration.mjs` con Chromium de Playwright instalado. Los checks usan datos simulados y no acreditan persistencia NVS ni red real.

## Actualización: validación física del APK

Compilación Android e instalación en S21 confirmadas. Se probaron el guardado del AP, limpieza de contraseña y navegación. También conexión MQTT de la app, recepción sin BLE, deduplicación y recuperación tras detener/iniciar el broker.

La prueba de guardado DoH sigue pendiente. Push/webhooks y configuración completa desde cero no están acreditados.

Evidencia: [Configuración AP y MQTT](../evidence/2026-11-29-configuracion-app-mqtt.md).
