## ADDED Requirements

### Requirement: Indicador público de aprovisionamiento de Cebo

El nodo actualizado SHALL emitir en el estado v2 el booleano `connectivity_configured`, que indica si tiene configuración validada de Wi-Fi y URI MQTT recuperada o confirmada en el almacén persistente. El indicador SHALL excluir el SSID, la contraseña y la URI y SHALL permanecer independiente de `transport.wifi` y `transport.mqtt`. El lector actualizado SHALL aceptar estados v2 anteriores que omitan el campo.

#### Scenario: Confirmación de guardado por BLE

- **WHEN** una configuración válida queda persistida mediante `configure_connectivity`
- **THEN** el estado del nodo refleja `connectivity_configured: true`, incluso con STA y MQTT desconectados

#### Scenario: Fallo de persistencia

- **WHEN** el primer guardado falla
- **THEN** el estado conserva `connectivity_configured: false`
- **AND** si el fallo ocurre al reemplazar un registro válido que sigue disponible, se conserva el indicador verdadero
