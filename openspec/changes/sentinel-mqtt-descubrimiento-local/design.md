## Context
El PC ejecuta Mosquitto en Docker/WSL. La dirección anunciada debe ser alcanzable desde la Wi-Fi.

## Goals / Non-Goals
Aprovisionar Wi-Fi una vez, resolver el destino en cada red y mantener los modos manual y sin teléfono. No explorar rangos de IP.

## Decisions
Anuncio DNS-SD _mqtt._tcp.local. con TXT sentinel=1. Usar una coincidencia inequívoca; ante ambigüedad ofrecer manual. Consultar tras obtener IP y solo en Cebo, con cancelación y tiempo acotado; verificar sesión MQTT antes de declarar conectado.
En v2 configure_connectivity omite mqtt_uri en automático y conserva la URI válida en manual. Los registros anteriores con URI siguen siendo manuales. El estado opcional mqtt_discovery admite manual, idle, searching, found, failed y permite reconocer firmware compatible. cebo.retry_mqtt por BLE solicita un nuevo intento sin volver a guardar la Wi-Fi. V1 continúa manual.

## Risks / Trade-offs
Un anuncio en LAN no autentica al broker. El servicio se usa en la red de confianza ya aprobada. Los errores de descubrimiento o TCP dejan accesible BLE y el destino manual.
