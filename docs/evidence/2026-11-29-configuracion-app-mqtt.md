# Pruebas físicas: configuración AP y MQTT de la app

Entorno: ESP32-S3, APK real instalado en Samsung S21, Wi-Fi doméstica de 2.4 GHz y Mosquitto en Docker.

## Resultados observados

- AP: el nodo confirmó el guardado desde el formulario nuevo y el campo de contraseña quedó vacío.
- Se conservó el SSID y la contraseña anteriores. El teléfono se conectó al AP usando su credencial recordada.
- Red externa configurada desde la app. Auditoría completada y pasarela, AP, DHCP/NAT y DNS/DoH reportados en ejecución.
- Navegación por SentinelTest comprobada con los datos móviles apagados.
- MQTT de la app: conexión, desconexión y reconexión manual comprobadas.
- Con BLE desconectado, un acceso HTTP desde la PC produjo un evento nuevo en la app.
- Al reconectar BLE, ese evento permaneció único.
- Al detener Mosquitto, la app mostró MQTT desconectado y el nodo mostró error/reintento. HTTP y Telnet continuaron reportándose en ejecución.
- Tras iniciar Mosquitto, ambos enlaces MQTT se recuperaron. La app se reconectó manualmente.
- Después de la recuperación, otro acceso HTTP produjo un evento nuevo con BLE desconectado.

## Incidencias y límites

- La primera versión del formulario MQTT no logró conectar. Tras instalar el ajuste de creación explícita del WebSocket y diagnóstico por etapas, la conexión funcionó. No se aisló definitivamente la causa.
- Se observó una reconexión transitoria del MQTT del nodo; posteriormente permaneció conectado durante las pruebas. No acredita estabilidad prolongada.
- HTTP/Telnet durante el corte solo se observaron como estados reportados; no se probaron accesos durante ese intervalo.
- Tests app: 111 aprobados. Build web y compilación Android correctos; instalación del APK confirmada.
- No se probó guardar DoH desde el formulario nuevo: faltan la URL y la CA correspondientes.
- Estas pruebas usaron una placa con configuración previa; no acreditan configuración completa desde cero.
- Push con la app cerrada y webhooks siguen pendientes.
- Sin contraseñas, tokens ni claves privadas en esta evidencia.

## Configuración DoH y auditorías posteriores

- El nodo confirmó el guardado del resolver https://dns.google/dns-query y de su certificado CA público.
- Una auditoría fue rechazada con resource_error. La causa no quedó confirmada.
- Después de reiniciar la placa y sincronizar la hora, una auditoría nueva completó DNS, HTTPS y portal cautivo correctamente.
- La pasarela y sus servicios se reportaron en ejecución. El S21 conectado a SentinelTest, con datos móviles apagados, pudo abrir https://example.com.
- Tras detener la pasarela, otra auditoría completó las tres comprobaciones sin reiniciar y generó un identificador diferente.
- La app ahora muestra únicamente resultados vigentes para el nodo, arranque y trabajo actuales.
- Los identificadores completos y el estado de la orden quedaron en un apartado desplegable de detalles técnicos.
- Se compiló e instaló el APK actualizado y se confirmó la vista simplificada.
- El resource_error queda registrado como incidencia recuperada mediante reinicio, sin afirmar una solución definitiva.
