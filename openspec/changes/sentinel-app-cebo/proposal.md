# Proposal

**Acuerdos vigentes:** [alcance y reparto](../../../docs/mvp-policy.md) y [persistencia](../../../docs/persistence-policy.md). MQTT anónimo TCP/WS; BLE protegido y HTTPS/DoH conservan sus requisitos. Identidad, bonds, configuración aceptada e historial confirmado sobreviven a reinicio/corte normal; USB puede reinicializarlos. Los pendientes físicos requieren evidencia propia.

## Why

Los servicios Cebo requieren visualización MQTT en tiempo real, historial y visibilidad del envío de alertas.

## What Changes

- Responsable único: **Persona 4 — app, Android, broker y coordinación del laboratorio**. Los demás revisan y consumen su entrega, sin compartir autoría del cambio.
- Entregar app: cebo, historial y alertas conforme a R-04, R-06, R-10 y H-08.
- Exponer en Servicios la IPv4 Wi-Fi reportada por el nodo y el acceso HTTP copiable mientras el panel esté en ejecución. Añadir el campo opcional al contrato v2 sin cambiar los mensajes antiguos.
- Cierre observable: Cebo real visible por MQTT, control confirmado, historial y alertas internas/estado externo.
- Dependencias de integración: `sentinel-app-protocolo-v2`, `sentinel-cebo-eventos-historial`, `sentinel-alertas-webhook`.
- Los resultados de la app y la comprobación física se registran por separado.

## Capabilities

### New Capabilities

- `app-cebo`: App: Cebo, historial y alertas para completar la entrega integrada de Sentinel Node.

### Modified Capabilities

- `module-protocol`: admite IPv4 opcional y anulable en estado v2 de Cebo y confirmaciones con estado. Actualizar primero las apps que validan esquemas cerrados y luego el firmware que emite el campo.

## Impact

Archivos de futura implementación bajo propiedad de este autor:

- `app/src/features/cebo/`
- `app/src/ (registro de ruta y store Cebo)`
- `app/test/cebo*`
- `contracts/` y validador de firmware generado para la IPv4 de Cebo
- `docs/modules/app-cebo.md`

Coordinar los cambios del contrato con quien mantiene el firmware. Mostrar discontinuidades del historial y presentar los estados del nodo y del backend por separado.
