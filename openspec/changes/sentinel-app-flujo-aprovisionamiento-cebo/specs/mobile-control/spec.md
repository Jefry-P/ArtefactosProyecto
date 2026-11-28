## MODIFIED Requirements

### Requirement: Adaptadores reales separados de la interfaz

La aplicación SHALL conservar BLE protegido y MQTT/WS anónimo como adaptadores con contratos compartidos. La interfaz de producción SHALL conectar el nodo mediante BLE y SHALL retirar el formulario manual MQTT/WS. Los secretos Wi-Fi SHALL quedar fuera del historial y del paquete.

#### Scenario: Configuración de conexión

- **WHEN** se solicita conectar un nodo desde General
- **THEN** se abre la conexión BLE protegida o se informa la limitación o el fallo

#### Scenario: Android en red de confianza

- **WHEN** una integración invoca el adaptador MQTT con endpoint e ID de nodo en la red de confianza
- **THEN** el transporte conserva su funcionamiento sin cuentas ni CA MQTT

## ADDED Requirements

### Requirement: Aprovisionamiento contextual y accesible de Cebo

La aplicación SHALL ofrecer el aprovisionamiento por BLE protegido en un diálogo al pedir el perfil, abrir su sección o recibir un intento físico vigente. SHALL permitir continuar con lo guardado, editar en Reposo y cancelar. SHALL confirmar conectividad vigente antes de solicitar activación desde la app.

#### Scenario: Primer aprovisionamiento desde otro modo

- **WHEN** se solicita Cebo sin conectividad guardada desde Escudo o Sanitizador
- **THEN** la app explica la necesidad de pasar a Reposo y lo solicita únicamente con una acción explícita
- **AND** el usuario puede guardar por BLE y continuar después de la confirmación del nodo

#### Scenario: Configuración guardada

- **WHEN** se solicita Cebo con conectividad guardada en el arranque vigente
- **THEN** se puede continuar sin volver a ingresar secretos

#### Scenario: Intento físico rechazado

- **WHEN** el botón intenta seleccionar Cebo sin conectividad guardada y la app recibe el aviso BLE de la sesión vigente
- **THEN** se abre el diálogo y el nodo conserva los recursos y el perfil conforme a las reglas de admisión

#### Scenario: Cancelación y frescura

- **WHEN** se cancela, se cierra o cambia la sesión del nodo
- **THEN** se descartan los secretos del formulario y se restaura el foco
- **AND** polling, datos retenidos, mensajes obsoletos y recuperación histórica no reabren el diálogo

### Requirement: Seguimiento local de las acciones de General y Cebo

Los controles de General, Cebo y el diálogo SHALL identificar cada espera en el botón que la originó y finalizarla al recibir su resultado, perder el canal o vencer el plazo. La pestaña Cebo SHALL mostrar controles del módulo y herramientas disponibles y SHALL omitir tarjetas sin resultados.

#### Scenario: Orden sin confirmación

- **WHEN** se envía una acción y el nodo no confirma antes del plazo
- **THEN** el control deja de indicar espera y se informa que queda pendiente de confirmación
