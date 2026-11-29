# Sanitizador — DoH y protección completa

Encargo `sentinel-sanitizador-doh` (Persona 2). Implementado y probado en host; compilado contra el SDK de Arduino-ESP32 3.3.12. Pruebas en placa (1.4, 2.1, 2.2) **PENDIENTES**.

## Qué hace

El DNS local (encargo C) reenvía las consultas permitidas que no están en caché a un **endpoint DoH HTTPS** (RFC 8484, `POST application/dns-message`). Quien controla el Wi-Fi público no puede leer ni falsear esas consultas.

```
cliente ─DNS─► ESP32 (reglas → caché → DoH) ─HTTPS/TLS─► resolvedor autorizado
```

**Fallo cerrado.** Si DoH falla (certificado inválido, hora no válida, timeout, respuesta incoherente o sin memoria), el cliente recibe `SERVFAIL`. **Nunca se recurre a DNS en claro.**

## Configuración (solo BLE)

`sanitizador.configure_doh` `{endpoint, ca_certificate}` → `applied` con `result:null`.

| Campo | Reglas |
| --- | --- |
| `endpoint` | `https://host[:puerto][/ruta]`, ≤ 256. Sin usuario/contraseña, sin `?query` y sin `#fragmento` |
| `ca_certificate` | PEM de la CA en la que se confía, ≤ 1536 bytes, analizado con mbedTLS antes de aceptar |

- **Solo se confía en esa CA**: el bundle general no se usa. Se verifican cadena, nombre del host y vigencia. La verificación TLS **nunca se desactiva**.
- Persistencia en NVS `sanitiz_doh/cfg`: registro versionado, commit antes de confirmar. Si falla, `resource_error` y sigue la configuración anterior. Al reiniciar se recupera **sin conectar**. Un registro alterado se revalida y se informa (`system.status resource_error doh`).
- Puede cambiarse con la pasarela en marcha: los trabajadores recrean su cliente TLS y el estado vuelve a `starting`.
- Errores: `invalid_args` (URL o CA inválidas) y `resource_error`.

**Tamaño de la CA.** El contrato admite hasta 1536 bytes de PEM: caben raíces ECC (GTS Root R4, ISRG Root X2) y RSA-2048, pero **no** RSA-4096 (por ejemplo GTS Root R1 o ISRG Root X1). Hay que usar la raíz con la que realmente encadena el certificado ECDSA del resolvedor.

## Trabajadores y límites

| Límite | Valor |
| --- | --- |
| Trabajos TLS simultáneos | 1 tarea (pila de 10 KB en PSRAM). El diseño admite 2, pero en placa dos sesiones agotaban la RAM interna DMA que usa el AES de mbedTLS |
| Cola | 4 consultas de clientes + 1 sondeo |
| Timeout por operación HTTP | 5 s (el motor DNS vence la consulta a los 6 s) |
| Respuesta | HTTP 200, `Content-Type: application/dns-message`, ≤ 4096 bytes, ID 0 y la misma pregunta |
| Hora | Sin UTC confirmada por BLE en este arranque o antes de 2025-01-01 se rechaza TLS → `tls_error` |
| Conexión | Persistente por trabajador. Si el servidor la cierra, un reintento limpio; un error de certificado no se reintenta |

**Bootstrap.** Para conectar, el nombre del endpoint se resuelve con el DNS de la red de salida. Es un arranque explícito del propio cliente DoH: las consultas de los clientes nunca van por esa vía. Un DNS público que mienta solo puede provocar un fallo TLS (fallo cerrado), no una suplantación.

## Salud y estado de protección

- `doh.status`:
  - `stopped`: sin pasarela.
  - `starting`: arrancado o recién configurado, a la espera del primer éxito.
  - `running`: última operación correcta.
  - `error`: fallo, sin configurar o sin trabajadores.
- **Sondeo** `. IN NS` al arrancar la pasarela y tras cada espera, para confirmar la salud sin esperar tráfico.
- Tras un fallo, **reintentos con espera de 1, 2, 4… hasta 30 s**. Mientras dura la espera, `SERVFAIL` inmediato sin intentar nada. Un éxito vuelve a 1 s.
- Transiciones publicadas como `system.status`:
  - `upstream_unavailable/doh` al degradarse;
  - `recovered/doh` al volver.
  Cada consulta fallida genera además su evento `sanitizador.dns` (`failed`, con razón `tls_error`, `timeout`, `invalid_response` o `unavailable` y `doh:true`).
- **`gateway_status: running` solo** con auditoría vigente (DNS, HTTPS y portal `ok`), upstream `connected`, AP/DHCP/NAT en marcha, DNS `running` y DoH `running`. Si falta cualquiera, `degraded`. El esquema v2 rechaza `running` con DoH en error (lo comprueba la prueba).

## Elegir endpoint y CA

El operador aporta un endpoint autorizado; el firmware no fija proveedor. Para el laboratorio:

1. Elegir un resolvedor DoH público o propio (por ejemplo `https://dns.google/dns-query`).
2. Ver en el navegador del PC qué raíz firma su certificado. Para Google suele ser GTS Root R4 (ECDSA). Descargar el PEM desde el repositorio oficial de la CA.
3. Enviarlo con `configure_doh`. En la autoprueba se usan `SELFTEST_DOH_ENDPOINT` y `SELFTEST_DOH_CA` (ver `selftest.hpp`).

Si la raíz no es la correcta, el estado queda `doh:error` y los eventos dicen `tls_error`. Nunca resuelve en claro.

## Pruebas

Host (g++ con ASan/UBSan), `doh_test`:
- Validación de endpoint (credenciales, query, fragmento, puertos, longitud), CA y `Content-Type`.
- Persistencia: commit, fallo y corrupción.
- Salud: espera de 1 a 30 s, sondeo sin duplicados, cola acotada y cambio de generación al reconfigurar.
- Motor + DoH: ID 0 hacia arriba, ID del cliente de vuelta, `SERVFAIL` por fallo TLS y durante la espera, caché tras la caída.
- Módulo: configuración, recuperación sin conectar, pasarela `running` solo con todo sano, degradación y recuperación con eventos, reconfiguración en marcha y liberación al parar.

Los estados protegido y degradado validan contra `V2SanitizadorModule`, con control negativo.

En placa (pendiente):
- **1.4** Un cliente del AP resuelve un dominio permitido por DoH y uno bloqueado devuelve `NXDOMAIN`, con NAT y DoH reales. Se registran el endpoint y el resultado, sin secretos.
- **2.1** Al cortar y restaurar el upstream o el DoH, el estado se degrada, los clientes reciben `SERVFAIL`, luego se recupera y BLE sigue respondiendo.
- **2.2** Evidencia funcional del módulo completo (auditoría, pasarela, DNS y DoH).

## Verificación de integración P2 · 2026-11-29

Base `origin/develop` en `981e81e2b8a7`. Arranque en Idle con las tres factories registradas. Al iniciar Sanitizador, la configuración se recupera y los servicios esperan sus órdenes BLE.

La validación requiere DNS, HTTPS y portal con estado `ok` en la asociación actual. El nodo comprueba el SSID asociado al obtener IP. Una desconexión, pérdida de eventos de radio, cambio de configuración, BSSID o parámetros IPv4 invalida el resultado. También lo invalidan una auditoría nueva y un ajuste del reloj. Tras una caída de DoH con el mismo enlace, una operación TLS válida puede recuperar la protección si la auditoría sigue vigente.

En una parada, los trabajadores conservan la propiedad de sus sockets hasta finalizar. Un `gateway_start` recibido mientras alguno cierra devuelve `busy` antes de tocar el AP. El operador puede reintentar la orden. Durante el arranque del DNS, `starting` identifica el intervalo entre la creación de la tarea y la apertura de ambos sockets.

### Comprobaciones ejecutadas

| Comprobación | Resultado |
| --- | --- |
| `SENTINEL_SANITIZE=1 node firmware/test/sanitizador/run_host.mjs` | Pasaron módulo, auditoría, pasarela, DNS y DoH con ASan/UBSan. Se validaron 18 salidas de firmware con los esquemas v2. |
| Estados y fallos inyectados | Cubiertos portal cautivo, auditoría en curso, IP de otra red, desconexión/reconexión durante auditoría, cambio de reloj y de configuración, NAPT fallido, cierre DNS/TLS independiente, error de bind y reintento. |
| UTC y certificados en host | Intervalo válido, extremos inclusivos, intermedio expirado o futuro, reloj sin confirmar tras reinicio y época inválida. Se ejercitó el cálculo usado por ambos adaptadores TLS. |
| Regresiones de firmware | Pasaron núcleo, Escudo y Cebo en host, intercambios C++ con el códec compartido, pruebas de flags y guardas de compilación, y comprobación del sdkconfig QIO/OPI. |
| Contratos y app | 162 pruebas de contratos y 80 de app pasaron con Node 24.13.1. Pasaron TypeScript, Vite, Capacitor sync y Gradle `assembleDebug` offline con JDK 21. |
| Arduino | Compilación Windows con core ESP32 3.3.12, ESP32-S3, flash 16 MiB, QIO, PSRAM OPI y partición Sentinel. Imagen de 1 607 318 bytes sobre 4 194 304. Globales de 117 308 bytes. |
| Android | APK debug generado. SHA-256 `f12904b8fca81e319c54e3f4134e79b46f80c79d983ec6ff7a13a5e5de8325a9`. |

### Cómo se comprueba TLS

El SDK QIO/OPI precompilado omite `CONFIG_MBEDTLS_HAVE_TIME_DATE` y conserva la cadena recibida mediante `CONFIG_MBEDTLS_SSL_KEEP_PEER_CERTIFICATE`. La auditoría usa HTTPClient con NetworkClientSecure, el bundle oficial y el hostname original. Tras el handshake consulta el resultado de verificación y las fechas de cada certificado presentado antes de permitir el GET sobre ese socket. En TLS 1.2, la implementación correspondiente al SDK conserva en la sesión la cadena que acaba de parsear. El bundle de confianza identifica anclajes mediante nombre y clave. [Código de mbedTLS fijado por ESP-IDF 5.5.5](https://github.com/espressif/mbedtls/blob/9d669eadb1955d348986b9280156710aaaadf79f/library/ssl_tls.c#L8144)

DoH conserva esp_http_client, POST, sus límites y conexiones persistentes. Su callback de configuración instala únicamente la CA autorizada y exige verificación nativa de la cadena y del hostname. El callback X.509 conserva los errores nativos y añade el error de vigencia antes de que se envíe el POST. Se comprueba de nuevo el intervalo al reutilizar la conexión. Ambos caminos consultan la confirmación de `set_time` del arranque actual. [Configuración TLS de ESP-IDF 5.5.5](https://github.com/espressif/esp-idf/blob/v5.5.5/components/esp-tls/esp_tls_mbedtls.c#L954)

### Pendientes de aceptación

En una placa y red autorizadas quedan por verificar el arranque en Idle tras corte eléctrico, bonds y configuración persistida, BLE durante carga TLS, DHCP/NAT con cliente real, aislamiento DNS, filtrado y tiempos de parada. Incluir cadenas válidas, expiradas, futuras y con hostname incorrecto, desconexión durante auditoría y reintento tras cierre asíncrono. Las cifras del build describen el binario y la asignación estática.

Frente a `d3f567659d949eec53c6cf54476dd7792b94d027`, el único cambio en la app es la etiqueta española de `portal_clear`. La configuración inicial de AP y endpoint/CA requiere un emisor BLE autorizado de las órdenes existentes. La pantalla actual carece de esos dos formularios y el simulador de la app aún acepta `running` sin auditoría. Ambos puntos corresponden a P4 y afectan la demostración desde una instalación limpia.
