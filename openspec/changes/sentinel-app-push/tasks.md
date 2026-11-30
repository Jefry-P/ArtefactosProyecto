# Tasks

Responsable único de todas las casillas: **Persona 4**. Implementación inicial preparada; las casillas permanecen pendientes hasta completar su verificación, incluida la comprobación Android real.

## 1. Integración Android

- [ ] 1.1 Revisar proveedor/plugin y fijar dependencia compatible; verificar android:sync y build sin configuración privada en Git.
- [ ] 1.2 Implementar permisos/registro/renovación/baja HTTPS; probar permiso denegado, cambio de token y acceso cruzado.
- [ ] 1.3 Integrar recepción y tap con historial; probar evento disponible, pendiente y fuera de retención.
- [ ] 1.4 Documentar configuración Firebase local y límites de cierre/force-stop en docs/modules/app-push.md; verificar que no hay claves Admin ni tokens versionados.

## 2. Comprobación del incremento

- [ ] 2.1 Ejecutar tests, npm run build, android:sync y android:assemble; instalar en teléfono y registrar instalación real.
- [ ] 2.2 Cerrar app por recientes, generar incidente real Cebo y comprobar push/tap; registrar teléfono, permiso, hora e ID sin tokens.

## Workflow follow-up

- El coordinador actualiza el seguimiento OpenSpec con evidencia del autor; sus compañeros no necesitan ejecutar el CLI.
- Integrar por PR revisado por otro integrante. Commit, push, merge y archivado requieren la autorización correspondiente; esta propuesta no la otorga.

## Avance de implementación

- Plugin oficial Capacitor 8 fijado a 8.1.3; registro HTTPS, renovación por cambio de token y baja por instalación. Credencial solo en memoria durante la sesión.
- Referencia push validada; apertura de Cebo y recuperación del historial por canales existentes, sin inventar detalles.
- Laboratorio HTTPS con CA propia confiada únicamente en compilación debug y receptor webhook local.
- Pruebas de API y compilación web verificadas; compilación Android, permiso denegado real y recepción/tap con app cerrada permanecen pendientes.
