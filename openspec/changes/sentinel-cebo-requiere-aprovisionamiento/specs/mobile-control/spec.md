## ADDED Requirements

### Requirement: Control de activación de Cebo según el estado del nodo

La app SHALL habilitar la activación de Cebo únicamente cuando un estado vigente del nodo confirme el aprovisionamiento y existan las capacidades requeridas. SHALL mostrar el aprovisionamiento y la conexión MQTT por separado e indicar cómo guardar la configuración por BLE protegido. El simulador SHALL aplicar el requisito de admisión y emitir el mismo indicador que el firmware.

#### Scenario: Configuración aún sin confirmar

- **WHEN** el campo de aprovisionamiento falta o vale falso
- **THEN** la app mantiene deshabilitada la activación de Cebo e informa respectivamente que el estado es desconocido o que hace falta configurar Wi-Fi y MQTT

#### Scenario: Aprovisionamiento confirmado con MQTT desconectado

- **WHEN** un estado vigente confirma el aprovisionamiento pero el transporte MQTT del nodo está desconectado
- **THEN** la app permite activar Cebo si cuenta con el canal BLE disponible y mantiene visible la desconexión MQTT
