## MODIFIED Requirements

### Requirement: Descubrimiento y control de objetivo

La app SHALL mostrar el catálogo real por BLE y permitir selección, inicio, detención y cambio de objetivo con confirmación. Una sola acción de escaneo SHALL mostrar carga desde el toque hasta confirmar la primera página o presentar un error. La app SHALL solicitar esa página automáticamente para el `scan_id` completado.

#### Scenario: Sondeo antes de que el nodo empiece el escaneo

- **WHEN** el usuario toca «Escanear redes» y llega estado anterior, ACK o progreso del escaneo
- **THEN** la acción conserva su indicador y evita envíos duplicados hasta completar el escaneo y la primera consulta o alcanzar un error

#### Scenario: Catálogo paginado y reconexión

- **WHEN** se solicitan más redes o se recupera el enlace BLE
- **THEN** se conservan filas, cursor y objetivo confirmado para el catálogo vigente
- **AND** se deduplican redes por BSSID y se descartan respuestas de otro escaneo o consultas vencidas

#### Scenario: Descubrimiento y control de objetivo verificable

- **WHEN** se elige una red propia desde el teléfono
- **THEN** el nodo aplica el objetivo y la pantalla refleja ACK y estado real

### Requirement: Actividad e incidentes completos

La app SHALL mostrar actividad de radio, volumen de alertas, cobertura, recuperación e incidentes durante el monitoreo activo o transitoriamente pausado. SHALL mostrar la evidencia de todos los detectores con red, canal y tiempo o calidad.

#### Scenario: Actividad e incidentes completos verificable

- **WHEN** llega un evento de cada detector y un SSID duplicado benigno durante el monitoreo
- **THEN** se muestran datos y lenguaje de indicio sin convertir el duplicado en ataque
- **AND** una pausa conserva las secciones para explicar la cobertura y una detención las oculta
