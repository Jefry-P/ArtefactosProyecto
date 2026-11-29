## Diseño

La cabecera oscura, el azul de acción y las superficies neutras conservan la identidad de Sentinel. La jerarquía entre botones principales, acciones secundarias y módulos se refuerza mediante forma, color y peso tipográfico. Se toman como referencias la composición de [Microdose Studio](https://microdose.studio/) y la tipografía y los acentos de [Oussama](https://www.oussamaaz.dev/).

Se utiliza la tipografía nativa mediante `system-ui` para mantener la disponibilidad sin conexión. La navegación ocupa su espacio en el documento y se adapta a dos columnas en móvil. Los indicadores de foco aparecen con `:focus-visible`. Las transiciones son breves y se desactivan con `prefers-reduced-motion`.

Un pseudoelemento dentro del botón representa `aria-busy="true"`, conserva el texto visible y pasa a un aro estático con movimiento reducido. El Sanitizador reutiliza la espera de confirmación de las acciones compartidas e identifica el botón exacto, incluida la fila o la página solicitada. La conexión a la red externa y el arranque de la pasarela conservan el indicador mientras el nodo informa que continúan. La auditoría conserva su indicador mientras el nodo informa que está en ejecución. El estado de actividad no cambia la confirmación del comando ni la presentación de errores.
