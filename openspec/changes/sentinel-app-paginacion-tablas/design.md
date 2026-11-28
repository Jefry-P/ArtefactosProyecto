# Diseño

## Inventario

| Pantalla | Colección | Comportamiento previo |
| --- | --- | --- |
| General | Órdenes de la sesión | Hasta 32, las más recientes primero. |
| General | Historial de eventos | Hasta 256 por nodo, cursor de registro descendente. |
| Escudo | Incidentes e indicios | Filtro por detector; conserva el orden del historial. |
| Escudo | Redes cercanas | Tarjetas acumuladas a través de consultas BLE de hasta cuatro redes. |
| Escudo | Archivos USB y sus eventos | Archivos por fecha descendente; eventos en el orden archivado. |
| Sanitizador | Clientes conectados y reglas | Tablas acumuladas a través de consultas BLE de hasta cuatro filas. |
| Sanitizador | Dominios bloqueados | Primeros 15 bloqueos del historial. |
| Cebo | Intentos de acceso | Primeras 20 interacciones del historial. |
| Cebo | Actividad | Tabla fija de HTTP y Telnet. |

Las instrucciones de conexión, las evidencias por incidente y los resultados DNS/HTTPS/portal son detalles de cada vista. El gráfico de Escudo usa una ventana de 60 muestras.

## Decisiones

- Usar un componente de interfaz con botones nativos Anterior y Siguiente, un estado anunciado y nombres accesibles por colección. La paginación se calcula sobre los datos cargados y preserva los elementos de tabla, lista o tarjeta y las acciones de cada fila.
- Mostrar diez filas por página para historiales y archivos, y cuatro para las colecciones que ya solicitan lotes de cuatro al nodo. Los botones existentes de consulta usan el cursor del nodo, mientras los botones de paginación recorren las filas disponibles en memoria.
- Mantener el índice en el componente, con una clave por nodo y filtro cuando corresponda. Al reducirse el total, limitar el índice antes del renderizado para evitar páginas vacías y guardar el índice ajustado para futuras ampliaciones.
- Conservar el orden confirmado de origen al recortar la vista. Las filas pueden desplazarse cuando entran registros nuevos al principio. El almacenamiento, la deduplicación, los cursores y el contrato no requieren cambios de datos.

## Verificación

Comprobar con Chromium y datos de prueba locales la navegación y los límites de las ocho tablas, las tarjetas y los archivos. Cubrir actualización en vivo y reducción de colecciones, filtro vacío, cambio de nodo, navegación por teclado y acceso a los historiales antes truncados.
