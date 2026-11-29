## ADDED Requirements

### Requirement: Descubrimiento MQTT desde Cebo
El sistema SHALL permitir aprovisionar por BLE la Wi-Fi en modo automático sin URI, conservar las configuraciones manuales existentes y descubrir un broker Sentinel anunciado en la LAN tras obtener IP en Cebo.

#### Scenario: Encontrar el broker sin teléfono
- **WHEN** el nodo entra en Cebo mediante el botón y encuentra un único anuncio Sentinel válido
- **THEN** usa el destino anunciado y confirma MQTT conectado solo al establecer la sesión y su suscripción

#### Scenario: Descubrimiento o conexión fallidos
- **WHEN** el anuncio falta, es ambiguo o la conexión no se establece
- **THEN** la app ofrece reintentar o introducir una URI por BLE y la transición a Reposo sigue disponible

#### Scenario: Búsqueda prolongada, reintento y recuperación
- **WHEN** el estado vigente de Cebo indica búsqueda automática o conexión en curso
- **THEN** la app muestra progreso e indica si el intento sigue en curso después de 15 segundos de espera observada en pantalla
- **AND** si el nodo informa un fallo de MQTT automático, la app indica el fallo y el próximo reintento del nodo
- **AND** si el nodo vuelve a buscar o confirma la conexión, el aviso de MQTT refleja el nuevo estado y conserva otros diagnósticos vigentes y rechazos de órdenes
- **AND** el código genérico `resource_error` se presenta como diagnóstico del nodo, sin atribuirlo a un subsistema por sí solo

#### Scenario: Cambio de red
- **WHEN** el nodo vuelve a Cebo en otra red en modo automático
- **THEN** resuelve de nuevo el servicio sin depender de la última IP

#### Scenario: Compatibilidad manual
- **WHEN** existe configuración manual guardada
- **THEN** mantiene su URI y utiliza la conexión directa tras reiniciar
