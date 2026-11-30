# Pruebas de integración — 2026-11-29

Operadora: Kelly Ortega.
Rama: feat/integracion-cebo-app.
Referencia de app: 3146d8c.
Firmware: cargado después del merge dd54bd3; sin hash del binario registrado.
Equipo: Sentinel ESP32-S3, Samsung S10 y S21.
Entorno: redes propias/autorizadas, broker Mosquitto local.
Evidencia: observaciones físicas reportadas por la operadora, capturas y salidas de terminal. Las capturas originales no están incorporadas en este archivo.

Este registro no declara aceptación completa del proyecto.

## Sanitizador — pruebas físicas con S10

| Caso | Resultado observado | Estado |
| --- | --- | --- |
| Auditoría con hora sincronizada por BLE | DNS, HTTPS y portal cautivo correctos | PASS |
| HTTPS sin hora confirmada tras reinicio | No concluyente, no ejecutado y sin tiempo medido; después de sincronizar y repetir, correcto | OBSERVADO |
| Crear regla example.net con subdominios | Apareció sin actualizar manualmente; aumentó el número de reglas | PASS |
| Bloqueo de regla-s10.example.net | Evento reciente con origen real | PASS |
| Eliminar regla example.net | Disminuyó el número de reglas; example.net abrió sin nuevos bloqueos | PASS |
| Excepción exacta permitido.example.org | No aumentó el contador de bloqueos; el nombre no resolvió. El control control-s10.example.org sí produjo bloqueo real | PASS comparativo; sin captura DNS |
| Eliminar excepción | Permaneció una regla | PASS |
| Persistencia tras corte sin upload | example.org conservó acción bloquear e inclusión de subdominios | PASS |
| Pérdida de Coco | Red externa conectando, auditoría invalidada y pasarela degradada | PASS |
| Restauración de Coco | Reconexión automática; auditoría siguió invalidada y pasarela degradada hasta una nueva auditoría | PASS |
| Nueva auditoría tras reconectar | Tres comprobaciones correctas y pasarela en ejecución | PASS |
| Navegación tras recuperación | example.net abrió; fallos DNS permanecieron en 18 | PASS |
| Detener pasarela | Servicios detenidos, SentinelTest desapareció y BLE continuó conectado | PASS |
| Reiniciar pasarela | Servicios en ejecución, SentinelTest reapareció, navegación y cliente recuperados | PASS |
| Filtro después del reinicio | reinicio-s10.example.org apareció bloqueado con origen real | PASS |
| Volver a Reposo | SentinelTest desapareció y BLE siguió respondiendo | PASS |
| Regresar desde Reposo | Conexión a Coco y auditoría correcta sin reingresar credenciales ni sincronizar nuevamente la hora | PASS |
| Quitar Internet manteniendo Coco activo | Navegación falló, red externa siguió conectada, DoH pasó a error y pasarela a degradada | PASS |
| Restaurar Internet en Coco | DoH y pasarela se recuperaron sin nueva auditoría; rfc-editor.org volvió a cargar | PASS |

El S10 utilizó SentinelTest con datos móviles y DNS privado/seguro desactivados para las pruebas de filtrado. La pérdida de Internet del hotspot no equivale a aislar un fallo exclusivo del servidor DoH.

## Cebo — regresión física con firmware actualizado

Placa accesible en la LAN doméstica: 192.168.1.48.
Cliente S10 observado: 192.168.1.16. Laptop observada: 192.168.1.13.

| Caso | Resultado observado | Estado |
| --- | --- | --- |
| Inicio | HTTP y Telnet en ejecución, MQTT conectado | PASS |
| HTTP desde S10 | Panel de administración por HTTP | PASS |
| Autenticación ficticia HTTP | Rechazo y evento real de intento en /login | PASS |
| Notificación local en segundo plano | Llegó con app fuera de primer plano y pantalla encendida | PASS en condiciones probadas |
| Toque de notificación | Abrió Sentinel/Cebo y mostró alerta alta real de la laptop | PASS |
| Notificación local con pantalla bloqueada | Llegó manteniendo el proceso de la app disponible | PASS en condiciones probadas |
| Detener Cebo | HTTP y Telnet detenidos; BLE siguió conectado | PASS |
| HTTP después de detener | curl devolvió error 7 de conexión | PASS |
| Reiniciar Cebo | Servicios en ejecución y curl recibió HTML del panel | PASS |
| Saludo Telnet | Router management console y login | PASS |
| Timeout Telnet sin entrada | EOF b'' tras 5.1 s; conexiones activas volvieron a 0 de 6 | PASS |
| Evento Telnet con entrada ficticia | Apareció después de enviar un usuario ficticio | PASS |

Las alertas se provocaron con 20 GET secuenciales al señuelo propio. Son notificaciones locales, no evidencia de Firebase/push remoto ni de recepción con la app cerrada desde recientes.

Las conexiones Telnet sin entrada aumentaron métricas sin publicar un evento informativo. Revisados interaction.cpp y classifier.cpp: Connect no es publicable normalmente y Disconnect nunca publica; la escalada puede publicar por otra condición. No se identificó un fallo de historial por la ausencia de esos dos eventos.

## Escudo — sesión actual

| Caso | Resultado observado | Estado |
| --- | --- | --- |
| Exploración y selección | Red propia seleccionada, canal 6 | PASS |
| Monitoreo BLE | Captura en ejecución | PASS |
| Observación de radio | Captura mostró 4515 Beacon, 0 Deauth y 6 Disassoc | PASS de recepción |
| Intervalo sin estímulo de prueba | Los cuatro contadores de alertas permanecieron en 0; sin incidentes registrados | PASS del caso observado |

La ausencia de alertas no certifica seguridad ni valida por sí sola los cuatro detectores.

## Evidencia de sesiones anteriores

- Evil Twin: indicio real con hotspot propio y red propia; contador dejó de aumentar tras apagarlo. No repetido después del último merge de firmware.
- Cebo: autenticación Telnet, límite de intentos y conexiones, coexistencia HTTP/Telnet, alerta media/alta y persistencia del historial reportadas previamente. No todas repetidas en esta regresión.
- S21: bloqueo DNS y evento real confirmados después de desactivar DNS privado/seguro.
- App: incorporación del resumen DNS en historial en 3146d8c. Build y APK instalados; regresión física posterior en S10.

## Incidencias y límites abiertos

- Hubo fallos DNS capacity_exceeded en la sesión anterior del S21. No se cambiaron límites del firmware ni se atribuyen todos los fallos históricos a esa causa.
- resource_error inicial de auditoría y evento histórico de AP sin causa definitiva; no declarar resueltos.
- Historial mostró discontinuidades/rangos retenidos; falta determinar cuáles corresponden a sobrescritura esperada y cuáles requieren corrección.
- Documentación de alertas contiene afirmaciones antiguas sobre ausencia de notificaciones en segundo plano. En S10 llegaron en los casos descritos, sin garantía bajo suspensión prolongada.
- No hay archivos versionados bajo notifications/ en la rama inspeccionada. No se comprobó si P3 dispone de implementación en otra rama.
- Las fichas de encargos incluyen estados antiguos que no reflejan todos los servicios físicos ya probados.

## Pendientes para cierre

- Integración push HTTPS/Firebase con P3: registro, renovación/baja, permisos, recepción con app cerrada desde recientes y navegación al evento.
- Revisar/completar formularios AP y DoH de la app.
- Corte/restauración de MQTT y recuperación de eventos en Cebo.
- Validación específica de fallos TLS y caída exclusiva del resolvedor DoH con P2.
- Recopilar fixtures positivos/negativos y evidencia de detectores Escudo con P1. El encargo de laboratorio no exige generar ataques por radio.
- Consolidar matriz de aceptación completa, versiones e IDs disponibles con el equipo.
- Ejecutar comprobaciones finales de contratos/app y registrar resultados.
- Integración final y alertas OLED: coordinar evidencia con P1.

No se incluyen contraseñas, tokens ni claves de servicio.

## Actualización — corte y recuperación MQTT con S21

- Al detener Mosquitto, MQTT en nodo pasó automáticamente a error; HTTP/Telnet continuaron reportados en ejecución y BLE conectado.
- HTTP respondió durante el corte, tras corregir la conexión de la PC a la LAN doméstica. El timeout inicial ocurrió con la PC en otra red.
- Broker restaurado y anunciador disponible: MQTT en nodo volvió a connected sin reiniciar placa ni Cebo. Durante los reintentos apareció resource_error; su causa no quedó determinada.
- HTTP respondió después de recuperar MQTT. La app mostró eventos reales de la laptop a las 19:46:28 y 19:56:40.
- Resultado: PASS de caída detectada, continuidad HTTP y reconexión observada. BLE permaneció conectado, por lo que esta evidencia no demuestra por sí sola entrega o replay exclusivamente por MQTT.
- Incidencia adicional: el S10 dejó de encontrar Sentinel por BLE; el S21 sí conectó. Causa y recuperación del S10 pendientes.
