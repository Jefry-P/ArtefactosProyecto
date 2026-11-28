# Sanitizador — DNS local, reglas y caché

Encargo `sentinel-sanitizador-dns` (Persona 2). Implementado y probado en host; compilado contra el SDK de Arduino-ESP32 3.3.12. Pruebas en placa (2.1, 2.2) **PENDIENTES**.

## Qué hace

Con la pasarela en marcha, la ESP32 atiende DNS en **la IP del AP, puerto 53 (UDP y TCP)**. El DHCP del AP ofrece esa IP como servidor DNS, así que los clientes le preguntan a la ESP32 y no al Wi-Fi público.

Para cada consulta:

1. **Regla de bloqueo** → `NXDOMAIN`, contador `dns_blocked`, evento `sanitizador.dns` (`blocked`/`rule_block`).
2. **Caché vigente** → respuesta con TTL restante, contador `dns_cache_hits`.
3. **Resolvedor cifrado listo** (DoH, encargo D) → se reenvía y se espera.
4. **Sin resolvedor cifrado** → `SERVFAIL`, contador `dns_failures`, evento `failed`/`unavailable`. **Nunca se reenvía DNS plano**.

Con el encargo D el resolvedor es [DoH](sanitizador-doh.md). Si no está configurado o está caído, todo nombre permitido y no cacheado devuelve `SERVFAIL`: sin DoH no hay resolución.

## Órdenes (solo BLE)

| Orden | Resultado | Errores |
| --- | --- | --- |
| `sanitizador.rules.put` `{rule_id, domain, action, include_subdomains}` | `{kind:"sanitizador.rule", rule}` con el dominio normalizado | `invalid_args`, `capacity_exceeded` (32), `resource_error` |
| `sanitizador.rules.remove` `{rule_id}` | `{kind:"sanitizador.rule_removed", rule_id}` | `invalid_args` (no existe), `resource_error` |
| `sanitizador.rules.list` `{after, limit 1–4}` | `{kind:"sanitizador.rules", rules, next, more}` ordenado por `rule_id` | `invalid_args` |

Las reglas se pueden cambiar con la pasarela en marcha; se aplican al instante.

## Reglas

- Hasta **32**. El dominio se normaliza a minúsculas y sin punto final, y debe ser LDH (punycode para nombres internacionales).
- **Exacta** (`include_subdomains:false`): solo ese nombre. **Con subdominios**: el nombre y todo lo que termine en `.dominio`. `evil-bad.com` **no** coincide con `bad.com`.
- **Precedencia**: gana la regla de dominio más largo (más específica). A igual dominio, gana `allow`. Ejemplo: `block bad.com` + subdominios y `allow ok.bad.com` exacto → `ok.bad.com` permitido, `x.ok.bad.com` bloqueado.
- **Persistencia**: NVS `sanitiz_dns/rules`, registro versionado de tamaño fijo. Commit antes de confirmar; si falla, `resource_error` y siguen las anteriores. Al reiniciar se recuperan sin arrancar el servidor DNS. Un registro corrupto se informa (`system.status resource_error dns`) sin borrar.

## Límites

| Límite | Valor |
| --- | --- |
| Consulta de cliente | 1232 bytes, 1 pregunta, solo `OPT` en adicionales |
| Respuesta aceptada | 4096 bytes |
| UDP hacia el cliente | 512 sin EDNS; su EDNS hasta 1232. Si no cabe: `TC=1` y el cliente repite por TCP |
| TCP | 2 conexiones en espera, lectura acotada a 1,5 s |
| Consultas pendientes de DoH | 4; la quinta recibe `SERVFAIL` (`capacity_exceeded`) |
| Timeout de una pendiente | 6 s → `SERVFAIL` (`timeout`) |
| Caché | 32 entradas en PSRAM, TTL ≤ 3600 s; solo `NOERROR`/`NXDOMAIN` con TTL > 0 |

- Paquetes malformados (cabecera parcial se descarta; pregunta cortada, bytes sobrantes, `TC`, opcode distinto, compresión hacia delante o en ciclo, nombres > 255 octetos) → `FORMERR`, sin bloquear el control.
- Clase distinta de `IN` → `NOTIMP`, no se reenvía.
- Los sockets se atan a la IP del AP y solo se aceptan orígenes de su subred: la red de salida no puede usar este DNS.
- La tarea del servidor tiene su pila en PSRAM, para dejar la RAM interna a Wi-Fi y TLS.
- Salir del modo o `gateway_stop` cierra los sockets. `stopped()` espera a que la tarea termine.

## Eventos y métricas

- Evento `sanitizador.dns` **solo para bloqueos y fallos**: una resolución normal no genera evento, para no crear un historial de navegación. El mismo resultado para el mismo dominio y cliente se silencia 10 s. Cola de 8 y hasta 2 eventos por tick. Los nombres que no cumplen el formato del contrato solo cuentan.
- Métricas cada 10 s: `dns_queries`, `dns_blocked`, `dns_cache_hits` y `dns_failures` acumulados; `dns_latency_ms` es la media del intervalo de las resoluciones upstream, o `null`.

## Cobertura: lo que **no** filtra

Filtrar DNS local no bloquea todo el tráfico. Quedan fuera:

- apps con DNS fijo (por ejemplo `8.8.8.8:53`), que el NAT deja pasar;
- DoH o DoT propios de navegadores o apps, y el "DNS privado" de Android con un nombre configurado;
- acceso directo por IP.

## Pruebas

Host (g++ con ASan/UBSan), `dns_test`:
- Parser: truncamiento, ciclos de compresión, límites y EDNS.
- Reglas: precedencia, frontera de subdominio, límite de 32, paginación y persistencia (commit, fallo, corrupción).
- Caché: TTL descontado, vencimiento y límite.
- Motor: `SERVFAIL` sin resolvedor, ID 0 hacia DoH, respuesta con ID o pregunta ajena, `TC` por UDP, saturación y timeout.
- Órdenes BLE, evento y métricas.

Las salidas validan contra `V2SanitizadorModule`, los ACK `sanitizador.rule`/`rule_removed`/`rules`, `V2DnsDetails` y las métricas.

En placa (pendiente):
- **2.1** Un cliente del AP consulta un dominio bloqueado y recibe `NXDOMAIN`. Uno permitido recibe `SERVFAIL` hasta tener D. Las reglas se gestionan por BLE.
- **2.2** Desde la red de salida, el puerto 53 de la ESP32 no responde, y al cambiar de modo se liberan los sockets.

Autoprueba: si `sanitizador_selftest.h` define `SELFTEST_BLOCK_DOMAIN`, se crea esa regla al configurar el AP. Con `nslookup <dominio> 192.168.50.1` desde el cliente debe salir `NXDOMAIN`.
