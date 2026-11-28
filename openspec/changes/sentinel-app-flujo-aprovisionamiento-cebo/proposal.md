## Por qué

La configuración de conectividad está separada del momento en que se necesita. El botón físico tampoco distingue para la app un intento de Cebo rechazado de otros cambios de perfil.

## Qué cambia

- Retirar el formulario WS de General y mantener el transporte y el broker para sus consumidores.
- Aprovisionar por BLE desde un diálogo accesible que permite reutilizar lo guardado o pasar a Reposo para editar.
- Abrir el diálogo ante una solicitud de la interfaz o un intento físico con la sesión BLE vigente.
- Presentar esperas y errores junto a la acción, conservar las herramientas de Cebo y ocultar tarjetas sin resultados.

## Capacidades

### Capacidades modificadas

- `mobile-control` incorpora el diálogo de aprovisionamiento y retira el formulario manual MQTT/WS.
- `message-contracts` define la indicación transitoria del intento físico de seleccionar Cebo.

## Impacto

App, firmware y contrato v2. La detección física requiere firmware actualizado. La comprobación host complementa la validación en Android y ESP32.
