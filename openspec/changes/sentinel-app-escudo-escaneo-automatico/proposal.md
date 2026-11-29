## Por qué

Escudo requiere una acción adicional para consultar el catálogo y el sondeo puede mostrar temporalmente el estado de un escaneo anterior. Las secciones de monitoreo ocupan espacio antes de iniciar la captura.

## Cambios

- Consultar automáticamente la primera página al terminar el escaneo, con carga y errores visibles en la pantalla.
- Mantener el cursor, la navegación y el objetivo confirmado para el mismo catálogo al reconectar BLE.
- Mostrar la actividad, las alertas, la cobertura y los incidentes durante el monitoreo, incluidas las pausas transitorias.
- Conservar el archivo histórico USB disponible para su gestión sin conexión.

## Capacidades

### Capacidades modificadas

- `app-escudo` incorpora la consulta automática y acota la visibilidad del monitoreo.

## Impacto

Pantalla y sesión de Escudo, pruebas y comprobaciones Chromium. Se reutilizan el controlador BLE, los contratos y el paginador existentes. La interrupción del enlace y el orden de llegada de ACK y estado requieren reconciliación.
