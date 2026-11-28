## Diseño

La sesión de Escudo registra el intento local desde el toque y verifica en el estado del nodo el `scan_id` que corresponde al comando. La carga permanece activa mientras espera el estado terminal y la primera página. El ACK impulsa una consulta de estado y el sondeo compartido puede confirmar el resultado. Los plazos locales son 35 segundos para el escaneo y 20 segundos para cada consulta de catálogo.

El catálogo pertenece al nodo, al arranque y al `scan_id`. Cada consulta solicita hasta cuatro redes con el cursor confirmado. La sesión valida el ACK, el catálogo y el cursor antes de incorporar resultados por BSSID. Las páginas posteriores se solicitan bajo demanda. Una reconexión espera otro estado vivo y retoma una consulta de catálogo interrumpida si corresponde al mismo escaneo. El objetivo se obtiene del estado del nodo.

La interfaz conserva las secciones de monitoreo durante captura activa o pausada y dispone de indicadores de carga en los botones correspondientes. La recuperación BLE continúa a través del controlador compartido. El archivo USB tiene acceso independiente para mantener el flujo sin conexión.
