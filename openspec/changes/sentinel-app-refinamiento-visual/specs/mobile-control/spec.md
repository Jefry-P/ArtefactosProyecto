## ADDED Requirements

### Requirement: Jerarquía visual accesible sin conexión

La aplicación SHALL usar tipografía disponible sin conexión, distinguir la acción principal y la sección actual, ofrecer foco visible y mantener un contraste mínimo de 4.5:1 para texto operativo normal y 3:1 para indicadores de foco. La navegación SHALL formar parte del flujo y los controles táctiles principales tendrán una altura mínima de 44 píxeles CSS.

#### Scenario: Navegación en móvil o escritorio

- **WHEN** la persona navega con teclado o cambia el tamaño de la ventana
- **THEN** el foco y la sección activa se distinguen y la cabecera y la navegación permanecen en el flujo visible con desplazamiento normal

### Requirement: Actividad local en acciones asíncronas

La interfaz SHALL mostrar un indicador dentro de los botones con `aria-busy="true"` sin cubrir el resto del contenido. El Sanitizador SHALL marcar únicamente la consulta, formulario o fila que inició la operación. El guardado del historial USB SHALL indicar actividad en su control. Con movimiento reducido el indicador permanece visible y estático.

#### Scenario: Consulta lenta o fallida

- **WHEN** una acción del Sanitizador tarda en terminar
- **THEN** el botón correspondiente muestra actividad hasta que finaliza la espera
- **AND** al fallar, el indicador desaparece y se presenta el error existente

#### Scenario: Auditoría aceptada

- **WHEN** el comando termina y el nodo informa que la auditoría sigue en ejecución
- **THEN** el indicador permanece visible hasta que cambie el estado reportado
