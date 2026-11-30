# Push Android y laboratorio de alertas

Implementación inicial del encargo `sentinel-app-push`. No acredita todavía recepción física con app cerrada.

## Componentes

- Plugin oficial `@capacitor/push-notifications` 8.1.3, compatible con Capacitor 8.
- La app solicita permiso Android y obtiene el token FCM; lo registra por HTTPS con la credencial del nodo y un identificador estable por instalación.
- El servidor conserva el registro al cerrar la app. Al activarlo nuevamente o cambiar el token durante la sesión, se sustituye el destino del mismo par nodo/instalación.
- La credencial HTTPS y el token solo se mantienen en memoria en la app. La credencial debe introducirse de nuevo al abrir otra sesión para renovar o dar de baja. Renovar antes de 30 días. La interfaz no presenta una sesión nueva como registrada sin confirmación.
- El identificador de instalación y el vínculo público nodo/servidor se conservan localmente. Para cambiar de vínculo, dar de baja el anterior primero. Si se pierde la credencial, el operador debe retirar ese registro en el servidor; no borrar datos para fingir una baja.
- El push solo aporta una referencia validada, no un incidente confirmado. Al tocarlo se abre Cebo, se intenta recuperar el historial cuando haya un canal conectado al nodo correcto y se muestra detalle pendiente o discontinuidad si falta. El historial conserva su identidad original y no se inserta ningún evento fabricado desde el push.
- La baja se confirma en el servidor antes de borrar el vínculo local; un fallo permite reintentar.

## Configuración local

1. Crear proyecto Firebase y registrar el paquete `org.sentinelnode.app`.
2. Colocar el archivo de cliente en `app/android/app/google-services.json` (ignorado). Gradle ya aplica Google Services cuando existe.
3. La clave Admin pertenece únicamente al servidor: `notifications/config/fcm-service-account.json`. Nunca copiarla al APK.
4. Instalar dependencias, sincronizar Capacitor y compilar/instalar Android por consola.
5. En una LAN propia, con Mosquitto activo, ejecutar desde la raíz:

```bash
node notifications/scripts/setup-lab.mjs
node notifications/scripts/run-lab.mjs
```

El primer comando selecciona la IPv4 LAN, priorizando Wi-Fi; admite `--ip DIRECCION` para elegirla explícitamente. Genera una CA/certificado de laboratorio de 30 días, credencial aleatoria del nodo y configuración privada. No sobrescribe configuración ni certificados existentes. La IP tiene que coincidir con la LAN actual; si cambia, el certificado debe renovarse deliberadamente.

La API usa HTTPS puerto 8443; el receptor webhook usa HTTPS 9443 solo en loopback. El script muestra `push.configured` real de la instancia del servicio: no confundirlo con un envío aceptado por FCM.

Instalar **solo** `notifications/config/sentinel-lab-ca.crt`, certificado público, como certificado CA en el teléfono. Las compilaciones debug confían en CA de usuario mediante `debug-overrides`; release conserva las CA del sistema y requiere un certificado de servidor confiable por ese medio. La verificación TLS y del nombre/IP permanece activa. No instalar ni compartir archivos `.key`.

En la app, conectar el nodo por BLE, introducir `https://IP-DEL-PC:8443` y la credencial de `notifications/config/client-bearer.txt`. Activar push y comprobar registro y estado del servidor. La credencial se introduce en el campo de contraseña y nunca en la URL. Al reiniciar la app se requiere nuevamente para renovar/consultar; el registro ya almacenado en servidor sigue recibiendo avisos.

## Prueba real pendiente

1. Usar nodo real, Cebo activo, MQTT del nodo conectado y permiso Android concedido. Teléfono y servidor necesitan Internet para FCM.
2. Registrar la instalación, cerrar app retirándola de recientes y generar seis intentos de login ficticios contra el Cebo de la propia placa en menos de 60 segundos.
3. Verificar recepción visible, tocar push y comprobar que abre Cebo con el mismo ID del evento. Conectar BLE o MQTT si el historial aún no está disponible.
4. Correlacionar `event_id` del nodo, `webhook_received` y estado push `provider_accepted`; este último solo acredita aceptación del proveedor, no recepción/lectura.
5. Para probar corte del webhook, crear el archivo vacío `notifications/config/webhook-down`; el receptor responderá 503. Retirarlo permite reintentar. Verificar una entrega con el mismo ID; no tocar la clave ni borrar el volumen de estado.
6. Dar de baja desde la app y generar un incidente nuevo tras la ventana de supresión; no debe llegar otro push a esta instalación. Comprobar por separado permiso denegado, renovación y recuperación.

No usar «Forzar detención» para representar cierre por recientes. Force-stop, ausencia de servicios Google, falta de Internet y restricciones de batería del fabricante pueden impedir entrega. No se promete recepción universal.

## Verificación de software

Pruebas focalizadas: URL HTTPS sin credenciales, referencia de notificación limitada al contrato, registro/renovación/baja, rechazo de nodo cruzado y errores sin secretos. Suite app y build web comprobados en preparación. Scripts de laboratorio con validación de sintaxis y generación local de configuración/certificado. Android y FCM real requieren evidencia del teléfono.

## Validación física realizada

El 30 de noviembre de 2026 se comprobó en S21 FE el registro HTTPS, la recepción con cierre por recientes, la apertura de Cebo, la recuperación del detalle por BLE y la baja. También se verificaron el webhook correlacionado y su recuperación tras un corte.

Evidencia: [Prueba física de push y webhook](../evidence/2026-11-30-push-webhook.md).
