# Spec Delta

## Purpose

Los servicios Cebo requieren visualización MQTT en tiempo real, historial y visibilidad del envío de alertas.

## ADDED Requirements

### Requirement: Tiempo real y control Cebo

La app SHALL mostrar estado HTTP/Telnet, métricas e incidentes reales por MQTT y confirmar control según disponibilidad.

#### Scenario: Tiempo real y control Cebo verificable

- **WHEN** un cliente accede a HTTP y Telnet
- **THEN** aparecen ambos tipos de interacción y los contadores correspondientes

#### Scenario: Dirección del ESP32 y URL del servicio HTTP

- **WHEN** un estado v2 vigente por BLE o MQTT indica Cebo con Wi-Fi conectada y una IPv4 asignada
- **THEN** Servicios muestra la IPv4 del ESP32 y permite copiarla
- **AND** si el panel HTTP figura en ejecución, permite copiar la URL HTTP de esa IPv4 en el puerto 80
- **AND** si el campo no existe, informa que el firmware no reporta la IPv4
- **AND** si el nodo aún espera la dirección, indica DHCP pendiente
- **AND** cuando el estado es antiguo o se pierde la conectividad, retira la dirección y las acciones de copiado

### Requirement: Historial e incidentes

La app SHALL conservar y recuperar historial limitado con dedup, filtros y huecos explícitos sin mostrar datos sensibles.

#### Scenario: Historial e incidentes verificable

- **WHEN** MQTT se desconecta y después repite un evento recuperado
- **THEN** el historial contiene un único registro por ID e indica pérdidas si existen

### Requirement: Alertas y entrega externa

La app SHALL mostrar alertas internas y estado autenticado de canales externos diferenciando envío de lectura.

#### Scenario: Alertas y entrega externa verificable

- **WHEN** un canal externo falla y otro acepta una alerta
- **THEN** la pantalla muestra ambos estados y el incidente sigue accesible

#### Scenario: Conexión MQTT explícita del teléfono

- **WHEN** el usuario introduce el WebSocket del broker para el nodo seleccionado
- **THEN** la app permite conectar, desconectar y reintentar reutilizando su transporte MQTT
- **AND** distingue su enlace del MQTT reportado por el nodo y no presenta la conexión al broker como prueba de recepción de datos del nodo
