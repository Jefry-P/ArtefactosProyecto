# Proposal

## Why

La OLED actual presenta conectividad genérica y no permite consultar alertas sin teléfono. Este incremento cubre la parte de software de las tareas 1.3 y 1.5 del [plan de integración](../sentinel-integracion-tres-modos/tasks.md).

## What Changes

- Mostrar fase, conectividad, datos del modo activo y diagnósticos locales en cuatro líneas.
- Mostrar la IPv4 STA vigente de Cebo en la cuarta línea de su vista normal.
- Dar prioridad temporal a la última alerta real y permitir consultarla periódicamente sin teléfono.
- Conservar los gestos físicos y el emparejamiento BLE protegido. La disponibilidad de módulos sigue dependiendo del firmware registrado.

## Capabilities

### Modified Capabilities

- `device-runtime` incorpora la vista contextual y la consulta local de alertas.

## Impact

Firmware común, SSD1306 y pruebas host. El journal y los contratos actuales aportan datos. La aceptación física requiere la OLED y los módulos pertinentes.
