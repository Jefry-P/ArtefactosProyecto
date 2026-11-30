# Alertas internas de la app (app abierta)

Alcance de esta etapa: avisar dentro de la app, con la app abierta. **No** incluye notificaciones locales de Android, push con la app cerrada, Firebase ni el servidor de alertas (`sentinel-app-push` sigue sin implementar y sus tareas siguen sin marcar).

## Qué genera una alerta
- Solo eventos `cebo.interaction` con severidad `warning` o `critical` (sospecha `medium` o `high`). Una conexión individual (`info`) no alerta (R-10).
- Escudo y Sanitizador no alertan por ahora; pendiente de decisión del equipo.
- Solo eventos **nuevos para el historial** y que no llegan mientras hay una recuperación `read_events` en curso. Los eventos recuperados se guardan en el historial, pero no suenan como alertas en vivo. Consecuencia conocida: un evento en vivo que coincida con una recuperación en curso entra al historial sin alerta.

## Cómo se muestran
- Panel «Actividad reciente» (5 más recientes), contador de no leídas, «Marcar como leídas», «Descartar» y «Abrir Cebo».
- Los eventos con `origin: simulated` se rotulan «SIMULADA» y el título añade «(simulada)».
- Redacción neutral: «Actividad sospechosa…». Nunca se habla de ataque confirmado ni de vulnerabilidad.
- No se muestran cuerpos, rutas ni credenciales; solo protocolo, origen IP:puerto, interacción y conteo/ventana.

## Límites
- Deduplicación por `device_id:message_id` (el mismo evento por otro canal no repite).
- Máximo 50 alertas, las más nuevas primero. Solo en memoria: se pierden al cerrar la app; el historial confirmado es la fuente de verdad.

## Pendiente / dependencias
- Eventos Cebo reales: dependen del firmware de Marcelo; por ahora se validan con el simulador.
- Notificaciones locales de Android: siguiente etapa, tras validar estas alertas.
- Push con app cerrada: Firebase + `sentinel-alertas-push-servidor`.

## Notificaciones locales de Android (app en uso)
- Plugin: `@capacitor/local-notifications` 8.3.1 (compatible con Capacitor 8.x; `peerDependencies: @capacitor/core >=8.0.0`). Se importa de forma estática. El objeto del plugin nunca debe pasar por una promesa: Capacitor responde a cualquier nombre (incluido `then`) como una llamada nativa, y en Android eso dejaba la consulta del permiso colgada sin error. Lo cubre `capacitorNotifier.test.ts`.
- **Qué hacen:** cada alerta nueva, en vivo y no repetida (la misma que entra al panel) también sale como notificación del sistema, con «(simulada)» en el título si el evento es simulado. Reutilizan la deduplicación y la regla de «no alertar eventos recuperados».
- **Permiso:** nunca se pide solo. Un botón «Permitir notificaciones» lo solicita (Android 13+). Si se deniega, el panel de la app sigue funcionando y se explica cómo activarlo en los ajustes. Un fallo al mostrar no interrumpe la app.
- **Canal:** `sentinel-cebo-alerts`, importancia normal.
- **Alarmas exactas:** no se usan ni se piden. Desde el plugin 8.3.0 el valor por defecto `isExactNotification: true` abre «Alarmas y recordatorios» en Android 12+ al programar; las alertas inmediatas lo fijan en `false`. No se añade `SCHEDULE_EXACT_ALARM` ni `USE_EXACT_ALARM`.
- **Límites:** son notificaciones **locales**. Solo se generan mientras el proceso de la app recibe eventos. En las pruebas, Android cerró la conexión MQTT unos 20 s después de pasar la app a segundo plano; con la conexión cerrada no llega nada, y no hay promesa de recepción con la app suspendida o cerrada. Eso corresponde al push con servidor y Firebase, pendiente. Tampoco hay garantía de entrega inmediata en modo ahorro de batería o Doze.
- **Al tocar una notificación o «Abrir Cebo»:** se selecciona Cebo y la pantalla se desplaza al selector de módulos, de modo que se ve el inicio de la sección aunque ya estuviera seleccionada y desplazada hacia abajo. Comprobado en el teléfono que el evento de toque llega.
- **Comprobado en el teléfono (Android):** gestión del permiso (activadas, denegadas, volver a solicitar), notificación en la barra con la app en uso, sin pantalla de «Alarmas y recordatorios», y toque que abre Cebo. No hay avisos con la app en segundo plano, como se esperaba.
- **Sin verificar:** el aspecto del icono pequeño por defecto.
