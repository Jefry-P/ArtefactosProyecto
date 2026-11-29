## ADDED Requirements

### Requirement: IPv4 local reportada por Cebo

El estado v2 de Cebo SHALL admitir `module.lan_ipv4` como campo opcional de tipo IPv4 o nulo, tanto en mensajes de estado como en ACK que incluyen estado. El campo describe la interfaz Wi-Fi del ESP32.

#### Scenario: Dirección asignada o pendiente

- **WHEN** un nodo que admite el campo informa estado de Cebo por BLE o MQTT
- **THEN** informa la dirección de la interfaz Wi-Fi cuando está asignada, o `null` cuando carece de una dirección
- **AND** los estados de nodos anteriores que omiten el campo siguen siendo válidos para la app actualizada
- **AND** el contrato rechaza direcciones que no sean IPv4 y el campo en otros módulos
