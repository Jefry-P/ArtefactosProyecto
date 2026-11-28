# Tareas

## 1. Paginación de la interfaz

- [x] 1.1 Incorporar la navegación compartida, integrarla en las tablas y listas inventariadas y comprobar en Chromium el orden, los tamaños y los estados vacíos.
- [x] 1.2 Verificar en Chromium el teclado, las actualizaciones en vivo, el ajuste al reducir filas y el reinicio de página por filtro o nodo. Confirmar que la navegación local conserva los cursores de recuperación y que sigue disponible la consulta de más filas.

## 2. Verificación integrada

- [x] 2.1 Ejecutar el build, las pruebas de app y la validación estricta de OpenSpec y registrar los resultados y el alcance de la comprobación.

## Resultados de verificación

- `npm run build` pasó con Node 24. Vite emitió su aviso de tamaño del paquete JavaScript.
- `npm run test:app` pasó con 74 pruebas y `openspec validate sentinel-app-paginacion-tablas --strict` validó el cambio.
- Con Vite local, `node --test app/checks/pagination-browser.mjs` pasó los cuatro recorridos en Chromium. Cubren las ocho tablas, el catálogo y los archivos USB con datos de contratos, IndexedDB y respuestas BLE de prueba. El runner usa el puerto 5173 por defecto y lee `SENTINEL_APP_URL` para usar otro. [Pruebas de paginación](../../../app/checks/pagination-browser.mjs).
- `node app/checks/escudo-browser.mjs` pasó con BLE de prueba. La comprobación general `npm run check:browser -w app` falló buscando la región «Estado de Escudo Pasivo». Una ejecución sobre una copia aislada de `HEAD` reprodujo el fallo. [Comprobación general](../../../app/checks/browser.mjs).
