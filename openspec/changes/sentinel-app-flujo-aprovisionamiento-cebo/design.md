## Contexto

El supervisor ya protege la admisión de Cebo y separa el registro persistido del estado de los transportes. El aviso anterior de error y el estado periódico no identifican un intento físico rechazado. El diario BLE recupera eventos anteriores, por lo que un evento persistido no sirve como disparador de interfaz.

## Decisiones

- Extender el estado v2 con un campo opcional en la notificación BLE de la pulsación. Mantener el estado normal para consumidores anteriores y no alterar las condiciones de transición ni persistencia.
- Usar el diálogo nativo para foco contenido, cierre con Escape y restauración del foco. Retener los datos del formulario solo durante el intento. Guardar y continuar son acciones independientes.
- Esperar el resultado por ID de orden y confirmar el perfil o el registro con estado vigente cuando proceda. La cancelación abandona la espera de la vista y puede descartar una orden todavía en cola. El nodo puede completar una orden ya enviada.
- Conservar acciones de Cebo y del servidor de notificaciones. Verificar WS desde el adaptador en el smoke contra el broker local.

## Riesgos y comprobación

El aviso requiere firmware actualizado. Las pruebas de navegador ejercitan las notificaciones y los cambios de perfil simulados. La validación del botón y del diálogo en Android físico sigue siendo una comprobación de integración.
