# Propuesta

## Motivación

El historial general puede llenar una pantalla con cientos de filas. Cebo y Sanitizador muestran solo las primeras filas de sus historiales aunque hay más registros disponibles en la app.

## Cambios

- Paginar órdenes, historial general, incidentes de Escudo, intentos de Cebo, clientes, reglas y bloqueos DNS.
- Paginar las redes cargadas y el historial archivado tras una reinstalación USB. La tabla fija de actividad de Cebo muestra ambos servicios en una página.
- Mantener disponibles las consultas por cursor, los controles existentes, la retención, el orden y los estados vacíos.

## Capacidades

### Capacidades modificadas

- `mobile-control` incorpora navegación paginada y accesible sobre las colecciones que ya recibe la app.

## Impacto

Pantallas y pruebas de la app React. Las listas en vivo pueden aumentar o reducir su tamaño y deben mantener una página válida. Las consultas del nodo, los contratos y el almacenamiento conservan su comportamiento.
