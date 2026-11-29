# Verificación de la activación de Cebo

| Comprobación | Resultado |
| --- | --- |
| `npm run test:firmware` | Aprobada. Las pruebas host ejercen el supervisor y el gestor de red del firmware con dobles de NVS y radio. Cubren registro ausente o dañado, fallo de guardado, rechazo desde Reposo y Escudo, pulsación corta, arranque directo, reinicio y broker desconectado. La interoperabilidad v2 comprobó 69 fixtures. |
| `npm run check:contracts` y `node firmware/tools/generate_validator.mjs --check` | 157 pruebas aprobadas. AJV y el validador C++ admiten el booleano y conservan la lectura de estados anteriores. |
| `npm run test:app` | 74 pruebas aprobadas. Se comprueba la admisión en el controlador, la recuperación del indicador simulado y el rechazo de reusar una orden privada con otros argumentos. |
| `node app/checks/cebo-provisioning-browser.mjs` | Aprobada en Chromium con la demo BLE en localhost. La activación permanece deshabilitada hasta recibir el estado aprovisionado. Después se aplica Cebo con MQTT desconectado. |
| Compilación web y Android debug | Aprobadas. Capacitor sincronizó la compilación en un directorio temporal y Gradle generó el APK. `apksigner verify` confirmó su firma. |
| Compilación oficial del firmware | Aprobada con Arduino CLI, core ESP32 3.3.12 y perfil ESP32-S3 N16R8 con partición Sentinel. Espacio de programa de 1 321 986 bytes y memoria dinámica global de 111 812 bytes. |
| Simulador MQTT | La entrada Node se pudo empaquetar y pasó la comprobación sintáctica. La suite de app ejerció su motor compartido y los comandos de la instancia simulada en Cebo. |

El campo `connectivity_configured` se emite desde el firmware actualizado. La validación estricta de los clientes anteriores requiere desplegar la app y el firmware juntos. Esta evidencia se limita a compilaciones, automatización local y dobles de hardware.
