# Diseño

## Admisión en el supervisor

El gestor de red ya valida y carga el registro de conectividad en NVS. El supervisor consulta ese resultado antes de cambiar fase, detener el perfil vigente o tomar la radio. `set_mode` y la pulsación corta llegan al mismo supervisor. El arranque directo de STA y el despacho de `cebo.start` también comprueban el requisito. Un rechazo de admisión usa `invalid_state`. La pantalla local indica que falta guardar Wi-Fi y MQTT.

El indicador sigue al registro validado durante el arranque o a la última escritura confirmada en NVS. La disponibilidad del broker y los reintentos de conexión permanecen en el estado del transporte.

## Estado y clientes

El firmware emite `connectivity_configured` como booleano en cada estado v2. El campo es opcional en el lector actualizado para aceptar mensajes anteriores. Si falta, la app indica que el aprovisionamiento es desconocido y bloquea la activación de Cebo. La disponibilidad del módulo se conserva como una capacidad aparte. Los consumidores con el esquema anterior validan el estado de forma estricta y deben actualizarse con el firmware.

El simulador comparte entre arranques solo un indicador de aprovisionamiento. El simulador MQTT de escritorio se inicia como una instancia de prueba ya aprovisionada. La aplicación de demostración arranca sin ese indicador confirmado y permite configurarlo por BLE simulado.

## Límites

Se mantienen el registro NVS, los requisitos BLE, la política de reinicio en Reposo y el protocolo de MQTT. Las comprobaciones automatizadas usan fixtures y procesos locales sin grabar una placa.
