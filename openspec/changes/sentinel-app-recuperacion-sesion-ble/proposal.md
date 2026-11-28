# Propuesta

## Motivo

Si el ESP32 se reinicia durante una operación BLE, una promesa del puente nativo puede retener la cola de órdenes y dejar ocupados los controles. La reconexión al mismo dispositivo también puede recibir callbacks atrasados de la conexión anterior.

## Cambios

- Vincular cada operación BLE, callback y sondeo a su sesión y limitar sus tiempos de espera.
- Permitir reconectar desde el control existente, consultar el estado y recuperar eventos desde el cursor confirmado.
- Reconciliar órdenes del mismo arranque con evidencia válida e indicar las órdenes que quedaron sin confirmar al detectar otro arranque. La reconexión solo envía consultas.

## Capacidades

### Capacidades existentes

- `mobile-control` incorpora la recuperación de la sesión BLE, el tratamiento de órdenes pendientes y la continuidad del historial.

## Impacto

La corrección abarca el adaptador Android BLE, el controlador y el estado en memoria de la app. Depende del plugin Capacitor instalado y de la identidad de nodo y arranque de los contratos vigentes. La comprobación automatizada simula cortes y callbacks tardíos. Quedan fuera de este cambio el firmware, los contratos, MQTT, la interfaz y las pruebas físicas.
