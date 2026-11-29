# Protección de activación de Cebo

## Motivo

El supervisor puede confirmar Cebo sin tener la configuración Wi-Fi y MQTT guardada. La app necesita distinguir este caso de un broker temporalmente fuera de línea.

## Cambios

- Exigir una configuración Wi-Fi y MQTT válida y persistida antes de activar Cebo por el botón o por comandos.
- Conservar el modo, la revisión y los recursos en uso cuando la solicitud se rechace por falta de configuración.
- Informar la disponibilidad de la configuración en el estado del nodo y reflejarla en la app y el simulador.

## Capacidades

### Capacidades nuevas

### Capacidades modificadas

- `device-runtime` incorpora el requisito de admisión al perfil Cebo.
- `message-contracts` incorpora un indicador público de configuración persistida en el estado v2.
- `mobile-control` aplica el indicador al control y al diagnóstico de la app.

## Impacto

Cambian el supervisor, la red del firmware, el estado v2, la app y los simuladores. Se reutilizan la configuración NVS y el rechazo `invalid_state`. App y firmware se despliegan juntos por la validación estricta de los estados. El broker, las particiones y el ciclo de vida BLE quedan fuera del alcance.
