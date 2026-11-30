# Incidencias BLE e historial (app móvil)

Estado de las incidencias vistas en las pruebas. Se distingue lo observado, lo deducido leyendo código y lo no confirmado. Ninguna causa de esta lista está marcada como reproducida.

## Historial: eventos nuevos no aparecen tras detener y reiniciar el simulador con el mismo ID
- **Observado (por la persona que probó):** después de detener y reiniciar el simulador con el mismo `device_id`, el historial de la app no se comportó bien.
- **Causa deducida leyendo el código, NO reproducida:** el simulador usa un `boot_id` nuevo y su diario vive en memoria, así que `journal_seq` vuelve a 1. `EventJournal` ordena y poda (256) solo por `journal_seq`, y el cursor guardado nunca baja (`Math.max`). Los eventos nuevos quedan por debajo de los viejos, pueden ocultarse o podarse y la recuperación por cursor no los pide.
- **Corrección:** un evento del arranque actual con `journal_seq` ≤ uno guardado de un arranque anterior se trata como diario reiniciado. Se archiva el historial previo (no se borra), el cursor vuelve a 0, se muestra un aviso y se recupera por cursor.
- **Reinicio normal frente a reinicio del diario:** el firmware real conserva el diario y sigue numerando tras reiniciar, así que un reinicio normal tiene `journal_seq` mayor y no dispara nada. Reproducir arranques viejos al recuperar tampoco dispara nada, porque solo se examinan eventos del arranque actual.
- **Límites conocidos:**
  - Si el diario reiniciado llega con un número mayor que todos los guardados, no hay choque y no se detecta; no se oculta nada, pero el cursor viejo sigue siendo mayor que el diario nuevo.
  - Un corte de energía que pierda el último registro del nodo podría dar un falso positivo (el historial se archiva, no se pierde).
  - El mismo caso con firmware reinstalado por USB está cubierto por el botón manual existente y por esta detección, pero no se ha probado con placa.

## BLE: «mensaje inválido descartado»
- **Hipótesis, sin confirmar:** fragmento de continuación huérfano al reconectar.
- **Cambio:** los huérfanos se ignoran en silencio; los errores reales indican la categoría (`fragmento`, `nodo distinto`, `formato`) para poder distinguirlos la próxima vez.

## MQTT: estado antiguo sin explicación
- Tras una conexión que funcionaba, un cierre inesperado ahora muestra un aviso. No hay reconexión automática (decisión deliberada).

## MQTT se cierra al pasar la app a segundo plano
- **Observado (APK, simulador y Mosquitto en marcha):** estable ~3 min con la app al frente. Al salir con Inicio, el contador de clientes del broker (`$SYS/broker/clients/connected`) bajó de 3 a 2 unos 20 s después de salir (22:37:20 tras salir a las 22:37). Al volver, la app mostraba MQTT desconectado y el broker seguía en 2.
- **Lectura:** el socket se cerró al pasar a segundo plano, no por el keepalive de 60 s. La causa exacta dentro de Android/WebView **no está confirmada**.
- **Cambio:** al volver a primer plano (`visibilitychange`), si la persona había conectado MQTT y no lo desconectó, la app reconecta una sola vez, espera un estado vivo del nodo y recupera desde el cursor confirmado. Los eventos se deduplican por `[device_id,message_id]` y el cursor solo avanza por páginas confirmadas, por lo que no se duplica ni se retrocede.
- **Alcance:** no mantiene MQTT en segundo plano ni envía notificaciones. BLE en segundo plano no se ha examinado.
- **Pendiente de confirmar en el teléfono:** que `visibilitychange` se dispare al volver en el APK.

## Puede esperar
- **«No encuentra la placa» tras desconectar:** no confirmada. Datos para decidir: el serial debe mostrar `advertising` tras desconectar; Android → Bluetooth → dispositivos conectados; ¿nRF Connect ve el anuncio?
- **«BLE en nodo: connected» desactualizado:** es el último valor informado por el nodo; solo etiqueta.
