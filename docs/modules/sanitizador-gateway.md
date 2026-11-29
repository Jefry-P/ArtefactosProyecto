# Sanitizador — pasarela AP/DHCP/NAT

Encargo `sentinel-sanitizador-pasarela` (Persona 2). Implementado por software y probado en host; pruebas en placa **PENDIENTES**.

## Cómo usarla (BLE autorizado)

1. `sanitizador.configure_upstream` (encargo A): red de salida guardada.
2. `sanitizador.configure_ap` `{ssid, wifi_password, ipv4, netmask}`: valida y guarda la configuración del AP en NVS (`sanitiz_ap`, registro versionado, commit antes del ACK). No arranca nada.
3. `sanitizador.gateway_start`: levanta AP + DHCP, engancha el conteo de tráfico y pide STA si hace falta. El estado pasa a `starting`; cuando el upstream tiene IP y no hay solapamiento de subred se activa NAPT.
4. `sanitizador.clients` `{limit 1–4, after?}`: página de clientes con lease DHCP, ordenada por MAC; `after` es la MAC del último cliente de la página anterior.
5. `sanitizador.gateway_stop`: NAPT off, desengancha el conteo, apaga AP/DHCP y vacía la tabla. La STA queda como estaba.

## Validación de `configure_ap`

| Campo | Regla |
| --- | --- |
| `ssid` | 1–32 bytes |
| `wifi_password` | 8–63 caracteres (WPA2) |
| `ipv4` | Privada RFC 1918, ni dirección de red ni broadcast |
| `netmask` | Contigua, entre /16 y /30 |

La contraseña nunca sale en estado, eventos, métricas ni logs.

## Errores

| Código | Cuándo |
| --- | --- |
| `invalid_args` | Configuración inválida o `limit` fuera de 1–4 |
| `invalid_state` | `gateway_start` sin AP configurado |
| `upstream_unavailable` | `gateway_start` sin red de salida |
| `busy` | `configure_ap`/`configure_upstream` con pasarela activa; `gateway_start` con auditoría en curso |
| `subnet_conflict` | La subred del AP se solapa con la del upstream (al arrancar o al recibir IP) |
| `resource_error` | NVS, AP, conteo o NAT fallan (`resource` indica cuál) |
| `capacity_exceeded` | Más de 8 clientes; el resto no se cuenta |

## Estado publicado

`gateway_status` **nunca es `running` en este encargo**: el contrato (`contracts/module-protocol.md`) exige AP/DHCP/NAT/DNS/DoH en marcha para anunciar la pasarela protegida. Con NAT activa y sin DoH se publica `degraded`. `ap`, `dhcp` y `nat` reportan `running`; desde el encargo C, `dns` también (ver [DNS local](sanitizador-dns.md)); `doh` sigue `available:false` hasta el encargo D.

| Interno | Publicado |
| --- | --- |
| Stopped | `stopped` |
| Starting | `starting` |
| Running (NAT activa) | `degraded` (hasta C/D) |
| Degraded (upstream caído) | `degraded`, `upstream: connecting` |
| Error | `error` + evento de diagnóstico |

## Clientes y tráfico

- Tabla fija de 8 entradas con contadores atómicos de bytes IPv4 por MAC (subida por MAC origen en `input`, bajada por MAC destino en `linkoutput` del netif del AP). Al arrancar el AP, esp_netif vuelve a registrar la interfaz de forma asíncrona y reescribe esos punteros; por eso el enganche se comprueba y se rehace en cada refresco. Los hooks se restauran al parar.
- Cada 2 s se refrescan RSSI (`esp_wifi_ap_get_sta_list`) e IP (`esp_netif_dhcps_get_clients_by_mac`). Un cliente sin lease no aparece en `sanitizador.clients`. RSSI desconocido → `rssi: null`.
- Métricas cada 10 s: clientes y bytes totales. Los campos DNS van a 0 y la latencia `null` hasta el encargo C.

## Cambio en el núcleo

`ModuleResources::stop_ap()` (default `false`) e implementación en `Network`: apaga NAPT si sigue, DHCP y AP, y deja el modo en STA o NULL. Solo para el perfil Sanitizador.

## Pruebas

Host (g++ con ASan/UBSan): `module_test`, `audit_test`, `gateway_test`. Las salidas de `gateway_test` validan contra `V2SanitizadorModule`, el ACK `sanitizador.clients` y `V2SanitizadorMetricValues`/envelope de métricas.

En placa (pendiente): un teléfono conectado al AP obtiene IP de 192.168.50.x y navega **por IP** (p. ej. `ping 1.1.1.1`). Los nombres pueden no resolver hasta el encargo C, porque DHCP ofrece la IP del AP como DNS.
