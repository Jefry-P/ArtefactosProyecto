# Prueba física de push y webhook — 30 de noviembre de 2026

Equipo: Samsung S21 FE y nodo node-441bf68c6658, en una LAN propia.

## Resultados confirmados

- APK Android compilado e instalado correctamente.
- Certificado CA del laboratorio instalado desde los ajustes de seguridad del teléfono.
- Instalación registrada por HTTPS con Firebase configurado en el servidor.
- Notificación recibida con la app cerrada por recientes.
- Al tocar la notificación, la app abrió Cebo sin necesitar una conexión BLE previa.
- Después de conectar BLE, se recuperó el detalle real del incidente.
- Push y webhook correlacionados con el evento boot-05c36bd04ae53a16aa3218bfe8389eb0:911.
- El servidor identificó y descartó mensajes MQTT duplicados.
- Durante un corte simulado del webhook, el push continuó llegando.
- El webhook reintentó el evento boot-05c36bd04ae53a16aa3218bfe8389eb0:1257 y lo recibió al restaurar el destino.
- Baja confirmada con 0 registros activos. En la repetición limpia posterior no llegó un push nuevo.

## Verificación de software

- App: 116 pruebas correctas y compilación web correcta.
- Servidor: 116 pruebas correctas, 0 fallos y 1 omitida por comprobar permisos exclusivos de POSIX.
- Sincronización Capacitor, compilación Android e instalación verificadas en Windows.

## Condiciones de la prueba

Cierre por recientes, no mediante Forzar detención. Servidor y broker encendidos, teléfono con Internet. APK debug con confianza en la CA de usuario del laboratorio. Estas pruebas no acreditan todas las restricciones de batería ni todos los dispositivos Android.

No se incluyen tokens, credenciales ni claves privadas.
