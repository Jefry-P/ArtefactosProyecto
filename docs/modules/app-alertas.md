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
