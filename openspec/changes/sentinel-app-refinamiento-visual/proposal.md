## Motivo

La app Android necesita una jerarquía visual más clara para distinguir acciones, navegación y estados. Las operaciones lentas deben indicar actividad junto a la acción que la originó.

## Alcance

- Refinar la tipografía del sistema, contraste, navegación, foco y respuesta de los controles mediante estilos compartidos.
- Mostrar actividad en los botones que indiquen `aria-busy="true"` e instrumentar las acciones del Sanitizador y el guardado del historial USB.
- Preservar el flujo desplazable y la gestión vigente de las barras de sistema. Los cambios de los botones de General, Cebo y Escudo se coordinan en sus incrementos correspondientes.

## Impacto

El cambio afecta a la presentación en React y CSS. Se comprueba en Chromium y se mantiene la configuración existente de Android. Las comprobaciones en navegador usan datos sintéticos y no acreditan la integración física.
