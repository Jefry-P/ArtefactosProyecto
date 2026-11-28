## ADDED Requirements

### Requirement: Aviso BLE transitorio del intento físico de Cebo

El nodo SHALL marcar con `cebo_button: true` la notificación de estado v2 enviada por BLE tras un intento físico de seleccionar Cebo, aunque falte el aprovisionamiento. El campo SHALL ser opcional y no contener datos privados. SHALL omitirse en consultas, publicación MQTT, estados periódicos e historial.

#### Scenario: Rechazo sin cambiar recursos

- **WHEN** el botón solicita Cebo y falta el registro de conectividad
- **THEN** se conserva la protección del supervisor y el estado notificado indica el intento y el perfil actual

#### Scenario: Estado sin aviso

- **WHEN** se consulta estado o se recibe un estado v2 anterior sin el campo
- **THEN** se admite el estado y no se interpreta como intento físico
