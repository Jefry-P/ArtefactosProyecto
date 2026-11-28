# Mosquitto del MVP: LAN sin TLS ni cuentas

MQTT5/TCP **1883**, WebSocket **9001**. Conecta nodo, app y notificaciones sin usuario, contraseña, roles, ACL, certificados ni preparación de secretos. Usa la IP LAN del PC desde el teléfono; localhost en el teléfono no es el PC.

```sh
python3 broker/scripts/manage.py config
python3 broker/scripts/manage.py up
python3 broker/scripts/manage.py ps
node broker/scripts/smoke.mjs --restart
```

Con Docker nativo también: `docker compose -f broker/compose.yaml up -d`. El helper selecciona Docker Desktop Windows cuando el socket WSL no está disponible; no instala otro motor. La imagen y el entrypoint son oficiales. El volumen `mqtt-data` se conserva; no ejecutar down -v para reiniciar. Configuración fuente en config/mosquitto.conf.

Publicación LAN por defecto 0.0.0.0; `SENTINEL_BIND_IP` permite acotarla. El PC/teléfono/ESP32 deben poder comunicarse en la red propia/autorizada. Permitir los puertos pertinentes en el firewall local si hace falta. Wi-Fi con aislamiento requiere otra red/punto de acceso disponible; no se elimina aislamiento por software ni hace falta administrar router o DNS.

**Límite aprobado:** cualquier cliente que alcance el broker puede leer/publicar en cualquier topic, incluidos comandos y telemetría. El ID/topic del nodo enruta y no autentica. No hay confidencialidad, autenticidad del emisor ni aislamiento entre nodos. Usar LAN de confianza y no exponer estos puertos a Internet. Boot/revisión/TTL, deduplicación y ACK siguen verificándose en los consumidores; no sustituyen autenticación.

No se usan ni montan broker/.secrets, clients.json, password_file, ACL o CA antiguos. Se conservan fuera de Git si ya existen; no son un paso de instalación. Los scripts de generación/gestión de cuentas fueron retirados. El usuario Linux del proceso Mosquitto sigue existiendo por ser parte de la imagen, no una cuenta MQTT.

Usa `mqtt://IP-DEL-PC:1883` para la conexión manual del ESP32 y `ws://IP-DEL-PC:9001/mqtt` para la app. El ESP32 recibe por BLE protegido la configuración Wi-Fi y, si se elige el modo manual, la URI. En modo automático, Cebo busca el broker por DNS-SD. Contratos v1/v2 en [contracts](../contracts/module-protocol.md). BLE, HTTPS/DoH y claves de proveedores externos conservan sus requisitos.

## Descubrimiento automático de Cebo

El anunciante publica `_mqtt._tcp.local.` con TXT `sentinel=1`, el puerto MQTT TCP publicado en el host (1883 por defecto) y un registro A con la IPv4 actual de la interfaz seleccionada. Comprueba un CONNACK MQTT 5 exitoso en ese destino antes de anunciarlo, y repite la comprobación cada 3 segundos entre intentos. Si falla, retira el servicio. Si cambia la IPv4, vuelve a registrar el servicio cuando Mosquitto responde en la nueva IP. Al cerrar con Ctrl+C envía la baja DNS-SD. Ante un cierre abrupto o pérdida de enlace, el anuncio previo caduca según el TTL de 15 segundos.

### Windows con Docker Desktop y WSL

Inicia Mosquitto con `python3 broker/scripts/manage.py up` desde WSL. Docker Desktop publica TCP 1883 y WebSocket 9001 en el host Windows incluso cuando se administra desde WSL. Conserva la publicación predeterminada para seguir un cambio de IP por DHCP. Si fijas `SENTINEL_BIND_IP`, debe coincidir con la IPv4 LAN y debes recrear la publicación si cambia. Revisa [la publicación de puertos de Docker Desktop](https://docs.docker.com/desktop/features/networking/).

Ejecuta el anunciante con **Python de Windows**, desde PowerShell en la raíz del proyecto. Usa una ruta accesible para Windows. Para el inicio programado puedes guardar `broker/` en una ruta local de Windows y ejecutar desde su carpeta padre.

```powershell
python -m venv broker/.venv
.\broker\.venv\Scripts\python.exe -m pip install -r broker/requirements-discovery.txt
.\broker\.venv\Scripts\python.exe broker/scripts/announce.py --list-interfaces
.\broker\.venv\Scripts\python.exe broker/scripts/announce.py --interface "Wi-Fi"
```

Sustituye `Wi-Fi` por el nombre exacto de la interfaz física en la lista. Elige la interfaz que comparte LAN con el ESP32. Debe tener una única IPv4 utilizable. El proceso espera si la interfaz se desconecta o si tiene cero o varias IPv4. Si usas otra publicación TCP en el host, indica su puerto con `--port`.

Si ejecutas un motor Docker **dentro de la distribución WSL2 en modo NAT**, también necesitas que el puerto TCP publicado en WSL esté disponible en la IPv4 LAN de Windows. Usa Docker Desktop o configura explícitamente el reenvío TCP a WSL en el host. Ese reenvío debe seguir los cambios de IP de WSL. El anunciante sigue ejecutándose en Windows. Consulta [redes NAT y reflejadas en WSL](https://learn.microsoft.com/windows/wsl/networking).

### Arranque desde WSL en modo reflejado

Ejecuta los comandos desde la raíz del repositorio. Esta variante sirve cuando el anunciante de Windows queda en `Esperando respuesta MQTT` y el broker sí acepta MQTT en la IPv4 LAN desde WSL. Mantén un solo anunciante para el broker. Un servicio transitorio de systemd permite cerrar la terminal y dura hasta que se detiene WSL.

```bash
wslinfo --networking-mode     # debe indicar mirrored
python3 broker/scripts/manage.py up
python3 broker/scripts/manage.py ps
venv="$HOME/.local/share/sentinel-broker/venv"
python3 -m venv "$venv"       # primera instalación
"$venv/bin/pip" install -r broker/requirements-discovery.txt
"$venv/bin/python" broker/scripts/announce.py --list-interfaces
```

Elige la interfaz cuya IPv4 coincida con la de Wi-Fi indicada por `Get-NetIPAddress -InterfaceAlias Wi-Fi -AddressFamily IPv4` en PowerShell. En este equipo se observó `eth4`; comprueba el nombre después de reiniciar. Sustituye ese valor si corresponde.

```bash
iface=eth4
systemd-run --user --unit=sentinel-mqtt-announce --collect \
  "$venv/bin/python" "$PWD/broker/scripts/announce.py" --interface "$iface"
journalctl --user -u sentinel-mqtt-announce -n 10 --no-pager
```

Si la unidad ya está activa, consulta el registro. Para cambiar de interfaz, detenla con `systemctl --user stop sentinel-mqtt-announce` y repite el arranque. La línea `Anunciado … → mqtt://…:1883` confirma que el anunciante recibió el CONNACK en la dirección publicada.

**Comprueba el anuncio desde otro equipo en la misma Wi-Fi que el ESP32** con los comandos del apartado «Comprobar desde la LAN autorizada». Debe aparecer una sola instancia Sentinel con TXT `sentinel=1`, puerto 1883 e IPv4 del broker. Si el puerto responde pero el servicio solo aparece dentro de WSL, revisa el trayecto multicast UDP 5353 entre WSL, Wi-Fi y el cliente. Una prueba TCP desde Windows o una consulta DNS-SD dentro de WSL solo comprueba su propio trayecto.

En la app, conecta por BLE, pasa a Reposo, abre la configuración de Cebo, elige **Buscar automáticamente**, guarda por BLE y pulsa **Continuar a Cebo**. Este paso importa si la última configuración guardada tenía una URI manual. Comprueba en el estado del nodo que Wi-Fi y MQTT llegan a conectados.

### Inicio persistente

Conserva `restart: unless-stopped` del broker y configura Docker Desktop para iniciar al entrar en Windows, si el equipo lo autoriza. Para el anunciante, crea manualmente una tarea en el Programador de tareas con desencadenador **Al iniciar sesión** y acción **Iniciar un programa**. Usa la ruta absoluta de `broker\.venv\Scripts\python.exe` como programa, `"C:\ruta\del\proyecto\broker\scripts\announce.py" --interface "Wi-Fi"` como argumentos y la raíz del proyecto como carpeta de inicio. Configura una sola instancia, desactiva el límite de duración de ejecución y habilita el reinicio tras error. El proceso puede empezar antes de Docker. Esperará la interfaz y el CONNACK. Para retirar la configuración, deshabilita o elimina la tarea. Detener solo Mosquitto hace que el anunciante retire el servicio y espere que vuelva.

En Linux nativo, ejecuta el mismo script en el host con un entorno virtual (`python3 -m venv broker/.venv` y `broker/.venv/bin/python -m pip install -r broker/requirements-discovery.txt`). Usa `broker/.venv/bin/python broker/scripts/announce.py --interface <nombre>`. Para inicio persistente, el administrador puede supervisar ese comando mediante su gestor de servicios, con una sola instancia y reinicio en caso de error.

### Comprobar desde la LAN autorizada

1. Con el anunciante activo, resuelve el servicio desde **otro equipo** en la misma Wi-Fi con `avahi-browse -rt _mqtt._tcp` (Linux con Avahi) o `dns-sd -B _mqtt._tcp local.` y luego `dns-sd -L "<instancia>" _mqtt._tcp local.` (macOS). Confirma el TXT, el puerto y que el destino resuelve a la IPv4 Wi-Fi del host. En macOS puedes consultar esa dirección con `dns-sd -G v4 "<destino>"`.
2. Desde ese equipo, verifica MQTT TCP en esa IPv4 con `mosquitto_pub -h <IP-WIFI> -p 1883 -q 1 -t sentinel/lab/discovery-check -m ok`. Con el ESP32, aprovisiona Wi-Fi en automático y entra en Cebo mediante el botón para verificar el flujo completo.
3. En un laboratorio sin usuarios conectados, para el broker con `python3 broker/scripts/manage.py stop` y comprueba que desaparece el anuncio. Vuelve a ejecutar `up` y comprueba que reaparece. Si cambias el host de red o se renueva su IPv4, consulta desde la nueva LAN y confirma la dirección sin reiniciar el anunciante.

El anunciante solo comprueba MQTT desde el host. La prueba entre equipos confirma el alcance real. La LAN debe transportar mDNS IPv4 (UDP 5353 a `224.0.0.251`) y permitir MQTT al puerto TCP publicado. El firewall, la VPN, las VLAN y el aislamiento Wi-Fi pueden impedir que llegue alguno de los protocolos. Revisa las reglas con quien administra el equipo. Si MQTT TCP sigue accesible pero mDNS está bloqueado, usa la URI manual. Si la app usa WebSocket, necesita además TCP 9001. Usa un solo anuncio Sentinel por LAN para que la selección sea inequívoca. DNS-SD y TXT no autentican el broker.

Para probar el anunciante, ejecuta `-m unittest discover -s broker/scripts -p "test_announce.py"` con el Python del entorno virtual. En WSL o Linux, `-p "test_*.py"` incluye también las pruebas del helper Compose.

P4 verifica acceso físico LAN y suscripciones de P3; no implementa cuentas/ACL. La entrega P1 y sus pendientes están en [la guía](../docs/guia-pruebas-persona-1.md). [Política vigente](../docs/mvp-policy.md).
