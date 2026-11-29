# Especificación del cambio

## ADDED Requirements

### Requirement: Navegación por los registros disponibles en la app

La app SHALL mostrar las colecciones variables en páginas y permitir recorrer todos sus registros cargados en el orden existente. Cuando haya más de una página SHALL ofrecer botones con nombres accesibles que indiquen la colección, límites de navegación y un estado anunciado con página, rango y total. Una colección de una sola página SHALL mostrar todas sus filas sin controles.

#### Scenario: Historiales y tablas de los módulos

- **WHEN** las órdenes, el historial general, los incidentes de Escudo, los intentos de Cebo o los bloqueos DNS ocupan varias páginas
- **THEN** se pueden recorrer las filas disponibles en su orden actual, incluidas las que antes quedaban ocultas después de los primeros 20 intentos o 15 bloqueos
- **AND** la actividad fija de Cebo muestra las filas HTTP y Telnet juntas

#### Scenario: Consultas y listas cargadas

- **WHEN** se cargan varias páginas del catálogo de Escudo, de clientes o de reglas
- **THEN** la app permite navegar por los registros ya cargados y mantiene disponible la consulta por cursor si el nodo ofrece más registros
- **AND** cada archivo USB y sus eventos se pueden consultar conservando el orden existente

### Requirement: Página válida con datos cambiantes

La app SHALL aplicar los filtros antes de paginar y volver a la primera página al cambiar de nodo o filtro. SHALL conservar la página visible mientras siga siendo válida, ajustar a la última página disponible si se reduce el total y mostrar el estado vacío correspondiente cuando no hay filas.

#### Scenario: Actualización mientras se consulta otra página

- **WHEN** llegan eventos en vivo, se actualizan clientes o se eliminan reglas
- **THEN** la tabla muestra registros actuales y el rango corresponde a una página válida
- **AND** navegar localmente conserva el cursor de recuperación, las señales de huecos, los límites de retención y las acciones de las filas

#### Scenario: Filtro de incidentes sin coincidencias

- **WHEN** se cambia el detector en Escudo mientras se consulta una página posterior
- **THEN** la primera página contiene solo los incidentes del detector elegido o aparece un mensaje si no hay coincidencias
