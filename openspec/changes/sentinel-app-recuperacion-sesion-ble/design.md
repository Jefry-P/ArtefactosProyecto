# Diseño

## Contexto

La sesión BLE debe sobrevivir al fallo de una llamada del puente Android. En la versión instalada del plugin, la cola de `BleClient` encadena el cierre y la reconexión detrás de la llamada en curso. El protocolo ya identifica el nodo, el arranque y cada orden. El journal de la app conserva un cursor confirmado por nodo.

## Decisiones

- Usar la API del puente del plugin con listeners removibles y una cola GATT por sesión. Al cerrar la sesión se cancelan las esperas locales, se eliminan listeners y temporizadores y se solicita un cierre nativo acotado antes de reconectar. Usar únicamente un timeout local sobre la cola global dejaría las llamadas futuras en la misma cola bloqueada.
- Las operaciones BLE encoladas y las entregas de callbacks conservan la sesión de origen. Una desconexión interrumpe consultas BLE y deja incierta una mutación que pudo alcanzar el nodo. Los metadatos protegidos o el estado vivo de un nuevo arranque interrumpen definitivamente los pendientes del anterior. Un estado o ACK válido del mismo arranque conserva la reconciliación existente.
- Usar la acción de reconexión existente con los pasos normales de selección, bond y acceso protegido. Consultar estado y recuperar desde IndexedDB. Solo se confirma un cursor con el ACK de página correlacionado y los datos requeridos ya guardados.

## Riesgos

- La identificación de eventos nativos del plugin depende de su versión fijada. Las pruebas verifican la eliminación de listeners, el descarte de callbacks tardíos y los límites de las esperas. Android y la placa requieren una comprobación física posterior.
- Una desconexión puede ocurrir después de aplicar una mutación y antes de recibir la evidencia. El estado de interrupción indica incertidumbre y evita un segundo envío automático.

## Integración

La corrección se instala con el siguiente build de la app y utiliza el almacenamiento y el protocolo existentes.
