# Verificación

## Chromium

Con un servidor Vite recién iniciado, ejecutar desde la raíz del repositorio:

```sh
SENTINEL_APP_URL=http://127.0.0.1:5191 node --test app/checks/visual-browser.mjs
SENTINEL_APP_URL=http://127.0.0.1:5191 node --test --test-name-pattern='Sanitizador pagina' app/checks/pagination-browser.mjs
```

Pasaron las tres comprobaciones visuales y la comprobación de paginación del Sanitizador. La revisión incluyó anchos de 320, 390 y 1440 px, foco al navegar con teclado, desplazamiento de la cabecera y ausencia de desplazamiento horizontal del documento. La app no solicitó fuentes ni recursos externos durante estas comprobaciones.

| Muestra | Contraste |
| --- | ---: |
| Texto de la navegación activa | 11,28:1 |
| Texto de la navegación desactivada | 5,45:1 |
| Texto del botón principal | 8,19:1 |
| Rótulo de sección y ejemplo de campo | 6,06:1 |
| Contorno del foco frente al fondo de navegación | 5,87:1 |

La consulta de clientes mantuvo el indicador hasta el ACK y devolvió el control tras un fallo de transporte. También se comprobó el indicador de auditoría mientras el nodo informa ejecución y el guardado del historial USB con una espera controlada. Con movimiento reducido, el aro siguió visible sin animación y la transición del botón se desactivó.

La variable opcional `SENTINEL_VISUAL_SCREENSHOTS` guarda capturas de General en los tres anchos y del Sanitizador con la consulta pendiente. Se inspeccionaron las capturas móvil y de escritorio.

## Compilación y límites

`npm run build -w app` compiló correctamente. Vite informó de un fragmento JavaScript mayor de 500 kB. `npm test -w app` completó 76 de 76 pruebas. El cambio pasó `openspec validate sentinel-app-refinamiento-visual --strict`.

La gestión nativa de las barras y los márgenes del sistema queda pendiente de comprobación en Android físico. Las pruebas de Chromium usan datos sintéticos y no verifican BLE físico.

En una ejecución de integración mientras entraban los cambios de otros módulos, el smoke general esperaba una región antigua de Escudo y la prueba de paginación de Cebo quedó detrás del nuevo diálogo de aprovisionamiento. La comprobación focalizada de paginación del Sanitizador se volvió a ejecutar y pasó con el servidor recién iniciado.
