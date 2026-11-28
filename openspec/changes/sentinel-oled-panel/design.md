# Design

## Context

Se aplica el [diseño de integración](../sentinel-integracion-tres-modos/design.md) sobre el supervisor, los snapshots de módulo y el journal existentes.

## Decisions

- La OLED muestra cuatro líneas de hasta 21 caracteres. Escudo usa el estado de captura y el canal observado en cobertura. Cebo muestra STA, MQTT y el estado de ambos listeners. Sanitizador consume su snapshot registrado para mostrar enlace, pasarela y clientes. Se usan etiquetas locales para estados conocidos y se indica cuando falta un dato.
- En Cebo, los estados de error de Wi-Fi y MQTT reflejan un intento fallido con reintento programado. La OLED los presenta como reintentos y da prioridad al estado actual del enlace MQTT sobre el resultado del descubrimiento. Los fallos de servicio vigentes siguen teniendo su propio diagnóstico.
- La cuarta línea de la vista normal de Cebo muestra `IP x.x.x.x` cuando Wi-Fi está conectada y STA tiene una IPv4. Se usa el mismo valor y formato que en el estado BLE/MQTT. El enlace MQTT puede seguir buscando. Los diagnósticos, el emparejamiento y la vista de alertas conservan su prioridad.
- Las alertas de módulo reales de severidad warning, error o critical se observan tras confirmar el journal. Se excluyen eventos administrativos del sistema. Al arrancar se recupera el último evento elegible mientras el journal valida sus registros. Solo se presenta UTC del evento o su edad monotónica si pertenece al arranque actual.
- Una alerta nueva abre su vista durante cinco segundos. Después se vuelve al estado y, en intervalos periódicos, se ofrece la consulta local. El código BLE prevalece. La pantalla de alerta conserva diagnósticos relevantes en su última línea.
- La E/S de pantalla se ejecuta en una tarea local con un buzón para el último cuadro de estado y otro para el código prioritario. Cada transferencia del driver oficial tiene un límite de 50 ms. El supervisor espera como máximo 1 s por la confirmación de pantalla durante el emparejamiento, sin detener el procesamiento del modo. Confirma solo con un resultado de la OLED o del modo serie de pruebas ya autorizado. El código temporal permanece en RAM durante la operación. [Driver oficial esp_lcd de ESP-IDF 5.5.5](https://github.com/espressif/esp-idf/blob/v5.5.5/components/esp_lcd/i2c/esp_lcd_panel_io_i2c_v2.c).

## Risks / Trade-offs

La lectura del snapshot y el formateo son acotados. La duración de la pantalla y la respuesta al fallo I2C se deben comprobar en placa. La rama base contiene fuentes de Escudo y Cebo. La vista de Sanitizador se comprueba con su snapshot de contrato hasta que el módulo se integre.

## Migration Plan

Compilar con el core oficial ESP32 3.3.12 y la partición Sentinel. Conservar la configuración y el journal existentes. La aceptación física permanece en el plan de integración.
