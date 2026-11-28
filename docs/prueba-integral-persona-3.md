# Prueba integral de Persona 3 con la ESP32 (encargos A–E)

Guía paso a paso para probar **de una sola vez** los cinco encargos con el circuito ya armado. Está pensada para la rama **local** `local/prueba-integral`, que une `sentinel-cebo-http`, `sentinel-cebo-telnet`, `sentinel-cebo-eventos-historial`, `sentinel-alertas-webhook` y `sentinel-alertas-push-servidor`. Esa rama **no se sube ni se abre como PR**: tiene Cebo activado y la salida serie de pruebas, que no deben llegar a `develop`.

Esta guía describe un procedimiento: **no acredita nada hasta que lo ejecutes**. Rellena la [tabla de resultados](#12-resultados-para-entregar) con PASS, FAIL o PENDIENTE, y no marques ninguna tarea sin evidencia.

## 0. Qué se prueba y qué no

| Encargo | Qué comprobarás aquí | Qué no se puede comprobar todavía |
| --- | --- | --- |
| A. Panel HTTP | Rutas, respuesta fija, que la contraseña de prueba no se refleja, límite de conexiones, inactividad, puerto cerrado al salir | — |
| B. Telnet | Saludo, contraseña, cierre tras 3 intentos, puerto 23 cerrado al salir | — |
| C. Eventos e historial | Clasificación (informativo, medio, alto), métricas, `cebo.stats`, `cebo.configure`, persistencia tras reiniciar, recuperación tras caer el broker | — (la pantalla Cebo tiene el botón **Consultar estadísticas**; la herramienta de línea de comandos de la sección 8.2 es una alternativa) |
| D. Webhook | Alerta de un incidente real en tu receptor, deduplicación, reintentos al caer el destino, estado autenticado | HTTPS con certificado de la LAN y consulta desde el **teléfono** (necesitan un certificado en el que confíe Android). Desde el navegador del PC sí se consulta, con HTTP en bucle local |
| E. Push | La API de registro (responde 503 sin credencial) y, **opcionalmente** con tu credencial de Firebase, el rechazo real de un token falso | El envío real a una instalación Android y la recepción con la app cerrada: necesitan la app de P4 y su `google-services.json` |

## 1. Antes de empezar

**Equipo.** ESP32-S3 con el botón en GPIO4–GND (OLED opcional), cable USB **de datos** en el conector **USB-UART**, un PC con Windows y un teléfono Android.

**Red.** PC, ESP32 y teléfono en la **misma red Wi-Fi propia**, de 2,4 GHz y sin «aislamiento de clientes». Apunta el SSID, la contraseña y la IPv4 del PC (`ipconfig`). No abras puertos del router: todo queda dentro de la LAN.

**Programas.** Arduino IDE 2 con el core **esp32 3.3.12**, Docker Desktop (iniciado), Node **24** y la app Android. Esta rama ya incluye la pantalla **Cebo de Red Local** de P4 (rama `feature/mobile-app`). En este PC **no hay Java ni Android SDK**, así que no puedes generar el APK aquí: pídele a P4 un APK de `feature/mobile-app` (sirve también el de `develop` para el emparejamiento, pero sin la pantalla Cebo nueva). El APK solo es imprescindible para el **BLE**; el resto lo puedes hacer desde el navegador del PC (sección 3.1).

**Código.** Estás en la rama local con todo unido:

```powershell
git branch --show-current          # debe decir: local/prueba-integral
git log --oneline -6
```

En esta rama, `firmwareSentinelNodeSentinelConfig.h` ya tiene `SENTINEL_MODULE_CEBO 1` y `SENTINEL_SERIAL_TEST_DISPLAY 1` (último commit local, `chore(local): activa Cebo…`); las demás ramas siguen con ambos en 0. Si tu circuito **tiene OLED**, puedes dejar la salida serie activa (el código también saldrá por serie) o ponerla a `0`.

**Terminales.** Abre varias ventanas de PowerShell en la raíz del repositorio y no las cierres: **A** (broker), **B** (receptor del webhook), **C** (servicio de notificaciones), **D** (pruebas y órdenes) y **E** (escucha MQTT).

## 2. Preparar y grabar el firmware

1. Con el IDE **cerrado**, instala las bibliotecas y la configuración de placa, una vez:

   ```powershell
   .\firmware\arduino\install-wolfmqtt.ps1
   .\firmware\arduino\install-board-config.ps1
   ```

2. Abre `firmware\SentinelNode\SentinelNode.ino` desde el repositorio completo y configura **Herramientas**:

   | Opción | Valor |
   | --- | --- |
   | Placa | ESP32S3 Dev Module (paquete oficial) |
   | Flash Size | 16MB |
   | Flash Mode | QIO 80MHz |
   | PSRAM | OPI PSRAM |
   | Partition Scheme | Sentinel standard USB (4MiB factory, no OTA) |
   | USB CDC On Boot | **Disabled** |
   | Puerto | El COM de la ESP32 |

3. Pulsa **Verificar**. **Resultado esperado:** compila sin errores. Una compilación equivalente de esta misma rama hecha con `arduino-cli` terminó con 1.321.554 bytes (31 % de la partición de 4 MiB) y 103.252 bytes de variables globales. Si falla aquí, anota el error completo y para: es lo primero que hay que resolver.
4. Para la **primera carga con esta tabla de particiones**, selecciona *Erase All Flash Before Sketch Upload → Enabled*, pulsa **Subir** y después vuelve a *Disabled*. Se pierden los datos anteriores y tendrás que emparejar de nuevo.
5. Abre el **Monitor serie a 115200** y pulsa RESET. **Resultado esperado:** una línea parecida a

   ```text
   Sentinel 0.1.0 device=node-aabbccddeeff boot=... flash=16777216 psram=8388608 profile=idle revision=0
   ```

   Apunta el `device=` completo: es tu ID de nodo.

   ```powershell
   $DEVICE = 'node-aabbccddeeff'     # sustituye por el tuyo
   ```

6. **Resultado esperado de arranque:** el perfil es `idle`. Sin OLED aparece `[P1 DISPLAY] OLED ABSENT`, y es lo correcto con la salida serie activa. Nada escucha en los puertos 80 ni 23 todavía.

> **Durante toda la prueba no pulses el botón de forma corta**: con Cebo y Escudo registrados, un toque corto cambia de modo. El toque largo (3 s) solo abre la ventana de emparejamiento.

## 3. Levantar el broker (terminal A)

```powershell
docker compose -f broker/compose.yaml up -d
docker compose -f broker/compose.yaml ps
```

**Resultado esperado:** el servicio `mosquitto` figura iniciado. Si Windows pide permiso de firewall, permítelo solo para **redes privadas**; la ESP32 debe poder llegar al puerto **1883** del PC. No uses `down -v`: borraría los mensajes persistentes.

En la **terminal E** deja una escucha abierta de todos los mensajes de Sentinel:

```powershell
docker compose -f broker/compose.yaml exec mosquitto mosquitto_sub -t "sentinel/#" -v
```

## 3.1 La app en el PC (ver y controlar Cebo sin APK)

La pantalla **Cebo de Red Local** (estado de HTTP y Telnet, **Iniciar/Detener Cebo**, **límites**, contadores e historial de intentos) funciona en el navegador del PC conectada al broker por MQTT sobre WebSocket. Lo único que **solo** hace la app del teléfono es el **BLE**: emparejar, enviar el Wi-Fi y cambiar a modo Cebo la primera vez.

Esta rama (`local/app-estado-canales`, y todas las que parten de ella) añade a esa pantalla dos tarjetas al final, sin tocar el resto: **Estadísticas** (envía `cebo.stats` y muestra si el nodo confirma la orden) y **Canales de alerta** (consulta la API de estado del servidor de notificaciones y muestra el webhook y el push). Son una ayuda local para probar; la versión definitiva es la tarea 1.3 de P4 (`sentinel-app-cebo`).

Prepárala una vez, en la raíz del repositorio:

```powershell
npm ci
npm run build
```

Y arráncala cuando la necesites (terminal F), con el broker ya levantado:

```powershell
npm run dev -w app -- --host 127.0.0.1
```

Abre **http://localhost:5173**. En la tarjeta **MQTT sobre WS** pon el endpoint `ws://localhost:9001/mqtt` y el **ID de nodo** (tu `$DEVICE`) y pulsa **Conectar WS**. Mientras el nodo no esté en modo Cebo no habrá estado en vivo y los botones de la pantalla estarán deshabilitados: es lo esperado.

### Ensayo previo sin la placa (recomendado)

Para ver la pantalla y entender los botones **antes** de tocar el hardware, hay dos ensayos con un nodo **simulado** (todo lo que ves es inventado y marcado como simulado):

1. **Demostración dentro de la app** (no necesita broker):

   ```powershell
   $env:VITE_SENTINEL_DEMO = '1'; npm run dev -w app -- --host 127.0.0.1
   ```

   Abre http://localhost:5173, pulsa **Buscar y conectar BLE** (conecta el nodo simulado), en **Perfiles de recursos** elige **Cebo** y abre la pestaña **Cebo de Red Local**. Al terminar, `Remove-Item Env:VITE_SENTINEL_DEMO` y reinicia el servidor.
2. **Nodo simulado por MQTT** (con el broker de la sección 3 levantado):

   ```powershell
   node --import tsx simulator/mqtt-node.ts --device sentinel-demo
   ```

   En la app normal (sin el modo demostración) usa `ws://localhost:9001/mqtt` e ID `sentinel-demo`.

Con el ensayo de demostración comprobé que la pantalla se abre y muestra los servicios, el límite y los botones. El ensayo por MQTT con el simulador no lo he ejecutado (Docker no estaba iniciado).

## 4. Emparejar y configurar la ESP32 desde la app

1. Cierra cualquier otro cliente BLE (nRF Connect, etc.): el nodo admite una conexión a la vez. Activa Bluetooth en el teléfono y abre la app Sentinel.
2. Mantén el botón de la ESP32 **3 segundos** (se abre una ventana de 120 s). En la tarjeta **Bluetooth protegido** pulsa **Buscar y conectar BLE**, elige el Sentinel y escribe las seis cifras que aparecen en el monitor serie como `[P1 PAIR CODE]`. **No guardes capturas ni logs con ese código.**
3. **Resultado esperado:** canal `connected`, cabecera **Protocolo 2**, estado **Actualizado en vivo**, el mismo `device_id` que en el monitor, perfil **Reposo**.
4. En la tarjeta **Conectividad del dispositivo** rellena la **SSID** y la contraseña de tu Wi-Fi y la **URI MQTT** `mqtt://IP-DEL-PC:1883` (la IP del PC, nunca `localhost`) y pulsa **Enviar configuración protegida**. **Resultado esperado:** la orden termina `applied` en *Órdenes de esta sesión*. Configurar no conecta nada todavía.
5. Pulsa **Sincronizar hora por BLE** (opcional, mejora la hora de los eventos).

## 5. Entrar en modo Cebo

1. En **General → Perfiles de recursos** pulsa **Cebo**. Si el botón está deshabilitado, el firmware no se compiló con Cebo activado: vuelve a la sección 2.
2. **Resultado esperado:** `set_mode` termina `applied`; el perfil pasa a Cebo y en la sección **Cebo de Red Local** aparecen **HTTP** y **Telnet**, primero `starting` y en unos segundos `running`, con *Conexiones activas 0 / 6*.
3. En la terminal E deben aparecer mensajes de `…/state`, `…/availability` (`online`) y, cada 5 s, `…/metrics` con `"scope":"cebo"`.
   Con la app web del PC (sección 3.1) conectada a ese nodo, la pestaña **Cebo de Red Local** muestra *Actualizado en vivo*, HTTP y Telnet *En ejecución*, *Conexiones activas 0 de 6* y los botones activos.
4. Averigua la IP de la ESP32. La ESP32 ya habló con tu broker, así que tu PC conoce su dirección física (los 12 dígitos de tu `device_id` son su MAC):

   ```powershell
   arp -a | findstr "aa-bb-cc-dd-ee-ff"      # tu MAC con guiones y en minúsculas
   $IP = '192.168.1.50'                       # la IP que aparezca
   ```

   Si no aparece, mira la lista de clientes de tu router.
5. Comprueba los puertos:

   ```powershell
   Test-NetConnection $IP -Port 80 | Select-Object TcpTestSucceeded
   Test-NetConnection $IP -Port 23 | Select-Object TcpTestSucceeded
   ```

   **Resultado esperado:** `True` en los dos.

## 6. Prueba A: panel HTTP ficticio

En la terminal D:

```powershell
curl.exe -i "http://$IP/"
curl.exe -i "http://$IP/admin"
curl.exe -i "http://$IP/robots.txt"
curl.exe -i "http://$IP/favicon.ico"
curl.exe -i "http://$IP/otra-ruta?token=MARCADOR-DEMO-123"
curl.exe -i -X POST -d "user=admin&pass=MARCADOR-DEMO-123" "http://$IP/login?token=MARCADOR-DEMO-123"
```

| Petición | Resultado esperado |
| --- | --- |
| `/`, `/admin` | `200` con un formulario de acceso ficticio |
| `/robots.txt` | `200`, `Disallow: /admin` |
| `/favicon.ico` y rutas desconocidas | `404` |
| `POST /login` | `200` con «Usuario o clave incorrectos.» y **sin repetir** `MARCADOR-DEMO-123` ni en el cuerpo ni en las cabeceras |

**Privacidad.** Busca `MARCADOR-DEMO-123` en el monitor serie, en la terminal E y en el historial de la app: **no debe aparecer en ningún sitio**.

**Límite de conexiones.** Abre seis conexiones sin esperar y pide `/` en cada una:

```powershell
$clients = 1..6 | ForEach-Object { $c = [Net.Sockets.TcpClient]::new(); try { $c.Connect($IP, 80) } catch { }; $c }
foreach ($c in $clients) { if ($c.Connected) { $s = $c.GetStream(); $b = [Text.Encoding]::ASCII.GetBytes("GET / HTTP/1.0`r`n`r`n"); $s.Write($b, 0, $b.Length) } }
Start-Sleep -Seconds 2
$n = 0; foreach ($c in $clients) { if ($c.Connected -and $c.Available -gt 0) { $n++ } }
"respuestas: $n de 6"
$clients | ForEach-Object { $_.Close() }
```

**Resultado esperado:** como máximo **4** respuestas.

**Inactividad.** El servidor debe cerrar una conexión que no envía nada pasados 5 s:

```powershell
$c = [Net.Sockets.TcpClient]::new($IP, 80)
Start-Sleep -Seconds 7
if ($c.Client.Poll(1000000, [Net.Sockets.SelectMode]::SelectRead) -and $c.Client.Available -eq 0) { 'cerrada por el servidor' } else { 'sigue abierta' }
$c.Close()
```

**Resultado esperado:** `cerrada por el servidor`.

## 7. Prueba B: Telnet simulado

Funciona sin instalar el cliente Telnet de Windows:

```powershell
$c = [Net.Sockets.TcpClient]::new($IP, 23); $s = $c.GetStream()
function Leer { Start-Sleep -Milliseconds 600; $buf = New-Object byte[] 1024; $t = ''
  while ($s.DataAvailable) { $n = $s.Read($buf, 0, $buf.Length); $t += [Text.Encoding]::GetEncoding('iso-8859-1').GetString($buf, 0, $n) }
  ($t -replace '[^\x20-\x7E\r\n]', '') }
function Enviar($t) { $b = [Text.Encoding]::ASCII.GetBytes($t + "`r`n"); $s.Write($b, 0, $b.Length); Leer }
Leer
Enviar 'admin'
Enviar 'MARCADOR-DEMO-123'
```

| Paso | Resultado esperado |
| --- | --- |
| Al conectar | `Router management console` y `login:` |
| Tras el usuario | `Password:` |
| Tras la contraseña | `Login incorrect` y de nuevo `login:` |
| Tras el **tercer** intento | `Too many failed attempts` y la conexión se cierra |

Repite `Enviar 'admin'` y `Enviar 'x'` hasta ver el cierre, y después `$c.Close()`. **Privacidad:** `MARCADOR-DEMO-123` no debe aparecer en ningún lado, igual que en HTTP. Como máximo hay 2 sesiones Telnet a la vez; una tercera se rechaza.

## 8. Prueba C: eventos, métricas, configuración y persistencia

### 8.1 Clasificación

Cada interacción de acceso, login o entrada genera un evento en la terminal E (`sentinel/v2/nodes/<id>/events`). La clasificación es por origen (tu PC) y protocolo:

1. Con las pruebas anteriores ya hay eventos `"suspicion":"informational"` (severidad `info`).

   > La ventana de conteo es de **60 s por origen y protocolo**. Antes de cada patrón de los pasos 2 y 3, **espera 65 s sin generar tráfico** hacia la ESP32; si no, el tráfico anterior suma y puedes ver `high` donde esperabas `medium`.
2. Genera un patrón repetido (5 o más intentos de login en menos de 60 s):

   ```powershell
   1..7 | ForEach-Object { curl.exe -s -o NUL -d "user=a&pass=b" "http://$IP/login"; Start-Sleep -Milliseconds 300 }
   ```

   **Resultado esperado:** un evento `"suspicion":"medium"`, severidad `warning`, con `"count":5` (o más) y evidencia `["auth_attempt","repeated_auth"]`. Los intentos siguientes dentro de 30 s **no** generan otro evento, pero los contadores sí suben.
3. Para el nivel alto (20 interacciones en 60 s):

   ```powershell
   1..25 | ForEach-Object { curl.exe -s -o NUL "http://$IP/"; }
   ```

   **Resultado esperado:** un evento `"suspicion":"high"`, severidad `critical`, evidencia `rate_threshold`.
4. En la app, **Historial de eventos** muestra las mismas interacciones (`http · IP:puerto · tipo`) con el mismo ID de evento que ves en la terminal E.

> Cada evento tiene un `message_id` del tipo `boot-…:N`. Apunta el de la alerta `warning`: lo compararás con el webhook.

### 8.2 Métricas y `cebo.stats`

Las métricas llegan cada 5 s (`…/metrics`) y se ven en la tabla **Actividad** de la pantalla Cebo. La orden `cebo.stats` devuelve los mismos valores a demanda: pulsa **Consultar estadísticas** (tarjeta *Estadísticas*, al final de la pantalla); **resultado esperado:** *Orden …: Aplicada* y la fila `cebo.stats … applied` en *Órdenes de esta sesión*. La pantalla no muestra el contenido de la respuesta; para verlo, usa la herramienta de línea de comandos (la parte de Node se explica en la sección 9):

```powershell
cd notifications
node scripts/node-command.mjs $DEVICE cebo.stats
cd ..
```

**Resultado esperado:** `ACK: applied` y un JSON con `http` y `telnet` (`connections`, `accesses`, `auth_attempts`, `inputs`, `active_connections`, `interactions_per_minute`, `alerts`), `rejected_connections` y `alerts`. Comprueba que `auth_attempts` de HTTP refleja **todos** tus intentos (también los que no generaron evento) y que `alerts` cuenta solo los eventos `medium` y `high` publicados.

### 8.3 Configuración y límite compartido

En la pestaña **Cebo de Red Local**, tarjeta **Configuración**, escribe *Conexiones simultáneas* **2** y *Tiempo de inactividad* **15000** ms y pulsa **Aplicar límites**. Alternativa por línea de comandos:

```powershell
cd notifications
node scripts/node-command.mjs $DEVICE cebo.configure --max 2 --idle 15000
cd ..
```

**Resultado esperado:** la orden termina aplicada (`ACK: applied` por línea de comandos). La pantalla muestra *Conexiones activas 0 de 2* y *Tiempo de inactividad 15 s* (pulsa **Consultar estado** en General si no se actualiza sola). Repite la prueba de seis conexiones de la sección 6: ahora el total entre HTTP y Telnet es 2. Después `cebo.stats` debe mostrar `rejected_connections` mayor que antes.

Una orden con valores fuera de rango (`--max 9`) se rechaza antes de enviarse.

### 8.4 Persistencia tras reiniciar

1. Con la configuración `--max 2 --idle 15000` aplicada, pulsa **RESET** en la ESP32 (sin volver a grabar). En el monitor, `device` se mantiene y `boot` cambia, y el perfil es **idle**.
2. **Resultado esperado:** con el nodo en Idle, **los puertos 80 y 23 están cerrados** (`Test-NetConnection $IP -Port 80` → `False`; si la IP cambió, vuelve a buscarla). La app se reconecta por BLE sin volver a emparejar.
3. En **General → Perfiles** pulsa **Cebo** de nuevo. **Resultado esperado:** el estado muestra `max_connections` **2** (la configuración se restauró sin reprogramar ni reconfigurar) y los servicios arrancan solo ahora.
4. En **Historial de eventos → Recuperar por cursor** deben seguir los eventos anteriores con **los mismos IDs**.
5. Restablece los valores por defecto:

   ```powershell
   cd notifications
   node scripts/node-command.mjs $DEVICE cebo.configure --max 6 --idle 5000
   cd ..
   ```

### 8.5 Caída y recuperación del broker

1. Detén solo el broker: `docker compose -f broker/compose.yaml stop`.
2. Genera un incidente (por ejemplo, los siete intentos de login de 8.1) y espera 20 s.
3. Arranca el broker: `docker compose -f broker/compose.yaml start`, y espera a que el nodo se reconecte (unos segundos, con reintentos de 1 a 30 s).
4. **Resultado esperado:** en la terminal E llegan los eventos generados durante la caída y las alertas **con el mismo `message_id`** de siempre. Los eventos antiguos pueden reenviarse; el consumidor los distingue por ID.

### 8.6 Detener Cebo y salir del modo

**Detener sin salir del modo.** En la pantalla Cebo pulsa **Detener Cebo**. **Resultado esperado:** HTTP y Telnet pasan a *Detenido*, los puertos 80 y 23 dan `False` en `Test-NetConnection`, y el perfil sigue siendo Cebo. **Iniciar Cebo** los vuelve a abrir (`True`).

**Salir del modo.** En **Perfiles** pulsa **Reposo**. **Resultado esperado:** `applied` y, pasados unos segundos, `Test-NetConnection $IP -Port 80` y `-Port 23` dan `False`: el modo cerró los servidores y no queda ninguna sesión.

## 9. Prueba D: componente de alertas con webhook

Se ejecuta en tu PC. Vuelve a poner el nodo en **Cebo** antes de empezar.

### 9.1 Preparar

```powershell
npm ci --workspace contracts          # una sola vez; instala lo que necesita contracts
npm run build -w contracts
cd notifications
npm ci
node scripts/local-test-config.mjs $DEVICE
```

La última orden crea `notifications\config\notifications.json` y la credencial de pruebas `notifications\config\local-test-token.txt`; ambos están ignorados por Git. Usa el broker de este PC, un webhook en `http://127.0.0.1:9099/hook` y la API de estado en `http://127.0.0.1:8443` (solo bucle local, sin TLS).

### 9.2 Arrancar

En la **terminal B** (receptor de prueba, imprime cada alerta):

```powershell
cd notifications
node scripts/webhook-receiver.mjs
```

En la **terminal C** (el componente):

```powershell
cd notifications
$env:NOTIFY_CONFIG = 'config\notifications.json'
npm start
```

**Resultado esperado en C:** líneas JSON con `"msg":"started"` y `"msg":"mqtt_connected"`.

### 9.3 Pruebas

Antes de empezar, en la terminal D: `$T = Get-Content notifications\config\local-test-token.txt`.

1. **Alerta real.** Espera 65 s sin tráfico y repite los siete intentos de login de 8.1. **Resultado esperado:** el receptor imprime **una** línea `ALERTA warning · boot-…:N · http auth_attempt desde <IP del PC> · count=5…`, con el `event_id` **igual** al `message_id` del evento `warning` que viste en la terminal E. Los eventos informativos no generan alerta.
2. **Sin repeticiones.** Vuelve a lanzar el incidente en menos de 30 s. **Resultado esperado:** no llega otra alerta del mismo origen. Si el nodo reenvía el mismo evento, el receptor no marca `REPETIDA`.
3. **Estado autenticado.**

   ```powershell
   curl.exe -s -H "Authorization: Bearer $T" "http://127.0.0.1:8443/v1/status?device_id=$DEVICE"
   ```

   **Resultado esperado:** `webhook` con `configured:true` y `last_delivery.status:"provider_accepted"` y el `event_id` de la alerta, `read_status:"unknown"`, `pending:0`; y `push` con `configured:false`. No aparece el token, ninguna URL ni IP.

   **Lo mismo desde la app web del PC** (sección 3.1): en la pestaña **Cebo de Red Local**, tarjeta **Canales de alerta**, escribe la dirección `http://127.0.0.1:8443` y como credencial el contenido de `notifications\config\local-test-token.txt` (el campo es de contraseña y no se guarda), y pulsa **Consultar canales**. **Resultado esperado:** tarjetas *Webhook* (*Configurado*, *Aceptado por el destino o proveedor (no implica lectura)* y el evento) y *Push Android* (*Sin configurar*, *Canal sin configurar: no afirma ninguna entrega*). Activa **Actualizar cada 5 s** para seguir en vivo el paso 5 (*Falló: Destino o proveedor no disponible* con *Pendientes 1*, y después *Aceptado* con *Pendientes 0*). La app solo admite HTTP para esta misma máquina; con otra IP exige HTTPS. El `local-test-config.mjs` ya permite los orígenes `http://localhost:5173` y `http://127.0.0.1:5173`; si ya generaste una configuración antes de esta rama, créala de nuevo con `--force`.
4. **Rechazos de la API.**

   ```powershell
   curl.exe -s -o NUL -w "%{http_code}`n" "http://127.0.0.1:8443/v1/status?device_id=$DEVICE"                                  # 401, sin credencial
   curl.exe -s -o NUL -w "%{http_code}`n" -H "Authorization: Bearer $T" "http://127.0.0.1:8443/v1/status?device_id=node-otro"    # 403, otro nodo
   curl.exe -s -o NUL -w "%{http_code}`n" -H "Authorization: Bearer $T" "http://127.0.0.1:8443/v1/status"                        # 400, falta device_id
   ```

5. **Destino caído y recuperado.** En la terminal B escribe `down` y Enter. Espera 65 s sin tráfico y repite los siete intentos de login (es un incidente nuevo, con otro ID). **Resultado esperado:**
   - el receptor imprime `RECHAZADA … → 503` varias veces, con intervalos de 1, 2, 4… hasta 30 s;
   - el estado de la API muestra `pending:1` y `last_delivery.error:"provider_unavailable"`.

   En B escribe `up`. **Resultado esperado:** llega **una sola** línea `ALERTA` con ese mismo `event_id`, y el estado queda `pending:0` y `provider_accepted`.
6. **Reinicio con algo pendiente.** Con el destino aún caído (`down`), espera otros 65 s, genera un incidente y comprueba `pending:1`; detén el componente con `Ctrl+C` en C, escribe `up` en B, y arráncalo otra vez (`npm start`). **Resultado esperado:** al arrancar entrega la alerta pendiente exactamente una vez.

Los eventos con origen `simulated` no generan alertas; los de tus pruebas son reales.

## 10. Prueba E: registro de instalaciones y push

**Estado:** el envío real a una instalación Android no puede probarse todavía: faltan el proyecto de Firebase con su credencial y la app de P4 registrando su token. Lo que sí puedes comprobar:

### 10.1 Sin credencial (ahora)

```powershell
curl.exe -s -o NUL -w "%{http_code}`n" -X POST -H "Authorization: Bearer $T" -H "Content-Type: application/json" `
  -d "{`"device_id`":`"$DEVICE`",`"installation_id`":`"inst-prueba`",`"platform`":`"android`",`"token`":`"FICTICIO-NO-USABLE`"}" `
  "http://127.0.0.1:8443/v1/registrations"
```

**Resultado esperado:** `503`: el canal push no tiene credencial configurada, así que no guarda tokens. El estado debe seguir mostrando `push.configured:false`.

### 10.2 Con tu credencial de Firebase (opcional)

Solo si ya creaste un proyecto de Firebase propio: guarda la cuenta de servicio como `notifications\config\fcm-service-account.json` (ignorado por Git; no la pegues en chats ni capturas), añade a `config\notifications.json` el bloque `"push": {"credential_file": "fcm-service-account.json"}` y reinicia el componente.

1. `GET /v1/status` debe mostrar `push.configured:true`.
2. Repite el `POST` de 10.1: ahora responde `200`. Una renovación con otro token sustituye al anterior; `DELETE http://127.0.0.1:8443/v1/registrations/inst-prueba` responde `200` también si no existe.
3. Provoca un incidente `warning`. Con un token **falso**, FCM lo rechaza: **resultado esperado** `push.last_delivery.error:"invalid_registration"` y la instalación desaparece del registro (un nuevo incidente no envía nada). Esto prueba la credencial y el adaptador contra el servidor real, **no** la recepción.
4. Los tokens no deben aparecer en la salida del componente ni en ninguna respuesta.

La recepción con la app cerrada y la apertura del incidente al tocar la notificación son del encargo Android de P4.

## 11. Cerrar la sesión

1. Deja las terminales con `Ctrl+C` (receptor y componente). Detén el broker sin borrar datos: `docker compose -f broker/compose.yaml stop`.
2. Pon el nodo en **Reposo** desde la app.
3. Borra lo que generó la prueba:

   ```powershell
   Remove-Item notifications\config\notifications.json, notifications\config\local-test-token.txt -ErrorAction SilentlyContinue
   Remove-Item notifications\state -Recurse -ErrorAction SilentlyContinue
   ```

4. Para volver a tu trabajo normal: `git switch feat/sentinel-alertas-push-servidor` (o la rama que necesites). Los flags de prueba, esta guía y los tres scripts de `notificationsscripts` existen **solo en `local/prueba-integral`**: no viajan a otras ramas. Si quieres conservar la guía fuera de la rama, cópiala antes de cambiar. La rama es solo tuya; no la subas. Cuando ya no la quieras: `git branch -D local/prueba-integral`.

## 12. Resultados para entregar

Registra el commit grabado (`git rev-parse --short HEAD`) y, por prueba, PASS, FAIL o PENDIENTE con los IDs de evento (nunca tokens, contraseñas ni el código de emparejamiento). Entrega los resultados por número de tarea a Jefry para el seguimiento oficial.

| Encargo y tarea | Qué la acredita | Sección | Resultado |
| --- | --- | --- | --- |
| A · 2.1 HTTP real y eventos | Respuestas, sin eco del marcador, eventos con IP y puerto 80 | 6 y 8.1 | |
| A · 2.2 Puerto 80 cerrado al salir | `Test-NetConnection` en `False` tras Reposo | 8.6 | |
| B · 1.4 / 2.1 Telnet real y eventos | Saludo, 3 intentos, cierre, eventos con puerto 23 | 7 y 8.1 | |
| B · 2.2 Puertos cerrados y sin sesiones | Puertos 80 y 23 en `False`, sin sesión residual | 8.6 | |
| C · 2.1 Clasificación y métricas por MQTT | Eventos `informational`, `medium` y `high`; `cebo.stats` coherente; topics del nodo | 8.1 a 8.3 | |
| C · 2.2 Persistencia y recuperación | Configuración restaurada, mismos IDs tras reiniciar y tras caer el broker | 8.4 y 8.5 | |
| D · 2.1 Alerta real al webhook | `event_id` del webhook igual al del evento del nodo | 9.3 (1 a 3) | |
| D · 2.2 Destino caído y recuperado | Reintentos, una sola entrega, estado y reinicio | 9.3 (5 y 6) | |
| E · 2.1 Push real a Android | Aceptación del proveedor y recepción con la app cerrada | 10 | PENDIENTE hasta tener Firebase y la app de P4 |
| E · 2.2 Fallo del proveedor y baja de registro | Token falso rechazado y registro retirado; sin tokens en logs | 10.2 | |

## 13. Si algo no sale

| Síntoma | Causa probable | Qué hacer |
| --- | --- | --- |
| **Verificar** falla con `#error` de partición o placa | No se instaló la configuración de placa o no está elegida la partición Sentinel | Repite `install-board-config.ps1` con el IDE cerrado y revisa la tabla de la sección 2 |
| No aparece `[P1 PAIR CODE]` | La ventana BLE no está abierta o falta el modo de pruebas | Mantén el botón 3 s *con el monitor ya abierto*; comprueba USB CDC On Boot en Disabled |
| El botón **Cebo** está deshabilitado | El firmware cargado no es el de esta rama | Verifica `SENTINEL_MODULE_CEBO 1` en `SentinelConfig.h` y vuelve a subir |
| HTTP/Telnet se quedan en `starting` | El nodo no tiene IPv4 de la LAN | Revisa SSID y contraseña, que la red sea de 2,4 GHz y la URI MQTT con la IP del PC |
| No llegan mensajes `sentinel/#` | El PC no es alcanzable por el puerto 1883 o hay aislamiento de clientes | Permite el puerto en el firewall privado o usa otra red |
| `arp` no muestra la ESP32 | Aún no se conectó al broker o no tienes su MAC bien | Espera unos segundos tras entrar en Cebo; usa la tabla de clientes del router |
| Los botones de la pantalla Cebo están deshabilitados | No hay estado en vivo: el WS no está conectado, el ID de nodo es otro o el nodo no está en Cebo | Conecta el WS (`ws://localhost:9001/mqtt` + tu `$DEVICE`) y espera unos 5 s a que llegue el estado |
| El panel *Canales de alerta* dice «No se pudo conectar… (CORS)» | El servicio no está en marcha, la dirección es otra o el origen de la app no está en `cors_origins` | Arranca el componente (sección 9.2), usa `http://127.0.0.1:8443` y regenera la configuración con `--force` si es anterior a esta rama |
| El panel dice «La credencial no es válida» | Credencial de otra configuración | Usa el `local-test-token.txt` actual (cada `--force` genera uno nuevo) |
| `node-command` dice «No llega ningún estado» | Nodo fuera de modo Cebo o sin MQTT | Entra en Cebo y comprueba la terminal E |
| `ACK: rejected` con `revision_conflict` | La revisión cambió justo antes | Repite la orden |
| El webhook no recibe nada | El incidente fue solo informativo, o cayó dentro de la ventana de 30 s | Genera el patrón de 5 logins y espera 35 s entre incidentes |
| `docker compose` no conecta | Docker Desktop no está iniciado | Ábrelo y espera a que termine de arrancar |

**No hagas:** abrir puertos del router, exponer la ESP32 ni el componente a Internet, usar `docker compose down -v`, guardar el código de emparejamiento, ni hacer commit de `notifications\config\*` (está ignorado) ni de los flags de esta rama.
