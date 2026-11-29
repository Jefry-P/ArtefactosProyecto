## ADDED Requirements

### Requirement: Admisión de Cebo con conectividad aprovisionada

El supervisor SHALL exigir un registro persistido y válido de Wi-Fi y URI MQTT para seleccionar Cebo o iniciar sus servicios. SHALL aplicar la misma condición al botón, a los comandos y al arranque de recursos. La conexión Wi-Fi o MQTT en curso no condiciona la admisión.

#### Scenario: Solicitud de Cebo sin configuración utilizable

- **WHEN** se solicita Cebo desde Reposo u otro perfil y falta el registro, es inválido o no se pudo guardar
- **THEN** se conserva el perfil, la fase, la revisión y los recursos actuales
- **AND** los comandos se rechazan con `invalid_state` y la pantalla local indica que falta aprovisionar Wi-Fi y MQTT

#### Scenario: Cebo con broker fuera de línea

- **WHEN** se solicita Cebo con un registro persistido válido y el broker todavía no responde
- **THEN** la admisión permite iniciar la transición y el estado del transporte informa su conexión o error de manera independiente

#### Scenario: Configuración recuperada tras reinicio

- **WHEN** el nodo se reinicia después de guardar la configuración
- **THEN** arranca en Reposo, conserva la posibilidad de seleccionar Cebo y no inicia STA, MQTT ni los servicios de Cebo hasta que se solicite el perfil
