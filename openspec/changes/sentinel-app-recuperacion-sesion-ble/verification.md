# Verificación de recuperación BLE

## Resultado automatizado

| Comprobación | Resultado |
| --- | --- |
| `openspec validate sentinel-app-recuperacion-sesion-ble --strict` | Delta válido. |
| `npm run test:app` | 74 pruebas pasaron con Node 24.13.1. Las pruebas de recuperación cubren cortes durante lectura y escritura, un callback que nunca llega, callbacks de una sesión cerrada, reconciliación del mismo arranque y reentrega de una página en otro arranque. |
| `npm run android:sync` | Compilaron TypeScript y Vite. Capacitor sincronizó el bundle con el plugin BLE 8.3.0. |
| `npm run android:assemble` | Gradle completó `assembleDebug` con JDK 21 y Android SDK 36. |

El puente BLE se sustituyó por dobles de prueba y el historial utilizó IndexedDB simulado. Vite emitió un aviso por tamaño del bundle y Gradle emitió avisos por repositorios `flatDir`.

## Comprobación pendiente

Queda pendiente comprobar en Android con un ESP32 real la caída durante una operación BLE, la reconexión desde la app y la continuidad del historial tras reinicio. Esta verificación se limitó a software y compilación.
