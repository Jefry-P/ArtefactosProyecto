# Tasks

Seguimiento de la app: **Persona 4**. La emisión de la IPv4 en firmware se verifica en la entrega del nodo.

## 1. Pantalla Cebo

- [ ] 1.1 Implementar controles/estado de servicios y métricas/gráficos; probar ACK pendiente/rechazado y ambos protocolos.
- [ ] 1.2 Implementar tabla/filtros/historial y alertas internas; verificar dedup, gap y ausencia de campos sensibles.
- [ ] 1.3 Integrar API de estado de notificaciones con configuración autorizada; probar error/autorización y documentar en docs/modules/app-cebo.md.
- [ ] 1.4 Ejecutar npm run test:app y npm run build; verificar gráficos y estado responsive.
- [x] 1.5 Validar la IPv4 opcional de Cebo en el contrato y mostrar la dirección y URL copiables con estado vigente.

## 2. Comprobación del incremento

- [ ] 2.1 Compilar Android y observar interacciones reales HTTP/Telnet por WS; comprobar alerta interna e historial.
- [ ] 2.2 Caer/restaurar MQTT y un canal externo; registrar recuperación y estados reales sin duplicación.
- [ ] 2.3 Comprobar desde Android físico la copia de la IPv4 y URL de Cebo con el ESP32 y el broker de la LAN autorizada.

## Workflow follow-up

- El coordinador actualiza el seguimiento OpenSpec con evidencia del autor; sus compañeros no necesitan ejecutar el CLI.
- Integrar por PR revisado por otro integrante. Commit, push, merge y archivado requieren la autorización correspondiente; esta propuesta no la otorga.
