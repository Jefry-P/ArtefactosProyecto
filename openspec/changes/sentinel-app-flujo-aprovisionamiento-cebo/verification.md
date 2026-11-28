## Verificación

- `openspec validate sentinel-app-flujo-aprovisionamiento-cebo --strict` validó el cambio.
- `npm run build` con Node 24 compiló contratos y app web. Vite avisó del tamaño del paquete principal.
- `npm run test:app` pasó 76 pruebas y `npm run check:contracts` pasó 158. `npm run test:firmware` pasó las pruebas host, incluida la admisión ante un registro ausente y la decodificación cruzada C++/AJV del aviso.
- Chromium pasó los checks de General, aprovisionamiento, Cebo simulado, paginación, visual y Escudo. El recorrido de Cebo cubre cancelación y foco, paso explícito a Reposo, uso de la configuración guardada, espera asociada a la orden y descarte de avisos repetidos, MQTT y de la sesión BLE anterior.
- `npm run check:mqtt -w app` y `npm run check:browser:mqtt -w app` pasaron contra Mosquitto local. El segundo conecta desde el adaptador, verifica el flujo de estado TCP→WS y confirma que el formulario WS está ausente de General.
- Arduino CLI compiló el sketch con el core oficial ESP32 3.3.12, ESP32S3 Dev Module, flash de 16 MiB, QIO, PSRAM OPI y partición Sentinel. Reportó 1 322 274 bytes de programa y 111 812 bytes de RAM global.

## Pendiente en hardware

Comprobar en Android con ESP32 emparejado que el botón abre el diálogo tanto cuando Cebo está aprovisionado como cuando el intento se rechaza. La compilación se hizo sin programar una placa. Los checks de navegador usaron un nodo simulado o fixtures.
