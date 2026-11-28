# Cambios de especificación

## ADDED Requirements

### Requirement: Recuperación de la sesión BLE

La app SHALL liberar el control cuando se pierde BLE o vence una operación del transporte y permitir reconectar desde el control existente. Cada intento SHALL aislar el sondeo y callbacks de las sesiones anteriores.

#### Scenario: Corte con una operación nativa pendiente

- **WHEN** el ESP32 se desconecta inesperadamente mientras espera una lectura o un fragmento de una orden
- **THEN** se interrumpe la operación sin esperar a que el callback atrasado libere la app
- **AND** una nueva conexión al mismo nodo admite consultas y los callbacks anteriores quedan descartados

#### Scenario: Operación nativa sin respuesta

- **WHEN** una lectura o escritura nativa queda sin respuesta y no se recibe aviso de desconexión
- **THEN** la app libera el control dentro de un plazo acotado y permite reconectar

#### Scenario: Notificación inválida con enlace establecido

- **WHEN** llega una notificación inválida o queda incompleta en una sesión Bluetooth operativa
- **THEN** la app descarta el mensaje y muestra un aviso específico mientras conserva el estado de la sesión y los errores de operación
- **AND** retira el aviso cuando recibe una notificación válida del nodo o termina la sesión

### Requirement: Reconciliación BLE y continuidad del historial después de un reinicio

La app SHALL consultar estado al reconectar y recuperar registros por el último cursor confirmado. Las órdenes mutantes solo se confirman con evidencia del arranque que las recibió. Si ese arranque termina antes de confirmar el resultado, la orden SHALL quedar interrumpida con resultado desconocido.

#### Scenario: Se pierde la confirmación de una mutación

- **WHEN** la conexión se interrumpe antes de confirmar una mutación
- **THEN** la app puede reconciliarla con un estado o ACK correlacionado del mismo arranque
- **AND** una solicitud encolada antes del corte no se envía automáticamente por otra sesión o canal

#### Scenario: Reconexión con arranque nuevo y página incompleta

- **WHEN** se reconecta al mismo nodo tras reiniciarse antes de confirmar la última página recibida
- **THEN** la app consulta el estado nuevo y recupera desde el cursor confirmado anteriormente
- **AND** conserva los eventos guardados, deduplica reentregas y mantiene interrumpidas las mutaciones sin confirmación del arranque anterior
