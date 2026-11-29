# Sanitizador — auditoría DNS/HTTPS/portal

Encargo `sentinel-sanitizador-auditoria` (Persona 2). Tareas 1.1–1.3 implementadas por software; pruebas en placa **PENDIENTES**.

## Cómo usarla (BLE autorizado)

1. `sanitizador.configure_upstream` `{ssid, wifi_password}`: guarda la red con commit en NVS y pide STA al gestor. No arranca AP, NAT, DNS ni DoH.
2. `sanitizador.audit` `{dns_name, https_url, portal_url}`: ACK `applied` con `{kind:"job", job_id:<command_id>}`. Es inicio de trabajo, no resultado.
3. El estado muestra `audit_status: running` y `audit_job_id`. Al terminar pasa a `complete` y se emite el evento `sanitizador.audit` con el `V2AuditResult`.
4. `sanitizador.audit_result` `{job_id}`: devuelve `{kind:"sanitizador.audit", audit}`. `audit:null` significa en curso o no retenido; el estado distingue ambos. Solo se retiene la última auditoría.

Errores: `upstream_unavailable` (sin red configurada), `busy` (auditoría en curso; también bloquea `configure_upstream`), `invalid_args`, `resource_error`. Las operaciones `sanitizador.*` solo se aceptan por BLE (gate del núcleo).

## Destinos

Los tres destinos son propios o autorizados por el equipo. No se guardan cuerpos, cabeceras ni URLs en eventos o logs.

| Argumento | Qué se espera del destino |
| --- | --- |
| `dns_name` | Un nombre que resuelve a una IPv4 pública. |
| `https_url` | HTTPS con certificado de una CA del bundle de ESP-IDF, nombre correcto y vigente. |
| `portal_url` | HTTP (o HTTPS) que responde **204 sin cuerpo**, al estilo `generate_204`. |

## Criterios de clasificación

Timeout por prueba: 5 s. Espera de conexión STA antes de auditar: 15 s.

| Prueba | Observación | status | evidence |
| --- | --- | --- | --- |
| DNS | IPv4 pública en < 5 s | ok | dns_answer |
| DNS | IPv4 privada/reservada (10/8, 172.16/12, 192.168/16, 127/8, 169.254/16, 100.64/10, 0/8) | warning | dns_answer, dns_mismatch |
| DNS | Sin respuesta en 5 s | failed | dns_timeout |
| DNS | Respuesta negativa antes de 5 s | failed | dns_mismatch |
| HTTPS | TLS válido y HTTP 2xx/3xx | ok | https_valid |
| HTTPS | TLS válido y HTTP 4xx/5xx | warning | https_valid |
| HTTPS | Cadena, nombre o fecha inválidos | failed | tls_invalid |
| HTTPS | Timeout o conexión rechazada | failed | https_timeout |
| HTTPS | UTC sin confirmar en este arranque o anterior a 2025-01-01 | inconclusive | not_run |
| HTTPS/Portal | Sin memoria para preparar TLS (`-0x7F00`) | inconclusive | not_run (+ `system.status` resource_error) |
| Portal | 204, o 2xx sin cuerpo | ok | portal_clear |
| Portal | 3xx (redirección no seguida) | warning | portal_redirect |
| Portal | Otra respuesta o cuerpo inesperado | warning | portal_content_mismatch |
| Portal | URL HTTPS con TLS inválido | warning | tls_invalid |
| Portal | Timeout o inalcanzable | inconclusive | portal_unreachable |
| Todas | Sin IP tras 15 s | inconclusive | no_upstream |

`connectivity`: `offline` sin upstream o con las tres pruebas fallidas/inalcanzables; `limited` con indicio de portal o TLS inválido; `online` con DNS válido y HTTPS o portal correctos; `unknown` en otro caso.

## Límites

- Una redirección o contenido alterado es indicio de portal cautivo, **no** MITM confirmado. No hay login automático ni se siguen formularios.
- Una IP privada puede ser DNS interno legítimo: se informa como diferencia, no como ataque.
- La verificación TLS nunca se desactiva. Sin hora válida HTTPS queda `inconclusive`.
- Salir del modo cancela la auditoría: la prueba en curso termina (máx. ~5 s), no se publica resultado y STA se libera después.

## Memoria TLS

El SDK precompilado del core 3.3.12 reserva la memoria de mbedTLS en RAM interna. Con BLE y supervisor activos la placa midió `internal_free=43856` e `internal_largest=31732`, y `mbedtls_ssl_setup` devolvió `-0x7F00`. El núcleo (`src/sentinel/tls_memory.cpp`) redirige desde después del arranque BLE las reservas de mbedTLS a PSRAM, con RAM interna de respaldo. La verificación de certificados no cambia. Prueba en placa: **PENDIENTE**.

## Capacidad publicada

El módulo publica `capabilities.sanitizador=true`: el modo y sus órdenes están disponibles (la app habilita el modo y `sanitizador.*`). Al entrar, la pasarela permanece detenida. La protección requiere los tres resultados favorables sobre la asociación actual y los servicios operativos de la [pasarela integrada](sanitizador-doh.md).

## Reloj

`set_time` por BLE ajusta el reloj del sistema (`settimeofday`). Tras un reinicio no hay hora válida hasta un nuevo `set_time`; HTTPS queda `inconclusive` mientras tanto. La app debería enviar `set_time` antes de auditar.

## Revisión pendiente de P1

Cambios fuera de la carpeta de P2 incluidos en esta rama para revisión del dueño: evidencia `portal_clear` (generador del contrato, schema, tipos y `v2_validator.h` regenerados) y `tls_memory.cpp` con su llamada en `runtime.cpp`.
