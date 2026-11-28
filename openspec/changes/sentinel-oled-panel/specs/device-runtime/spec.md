# Spec Delta

## ADDED Requirements

### Requirement: Vista OLED contextual

El firmware SHALL presentar perfil, fase y diagnósticos aplicables en la OLED 128×32. SHALL usar el estado real del módulo registrado y la conectividad pertinente, sin credenciales ni valores inventados.

#### Scenario: Estado de los tres modos

- **WHEN** el supervisor activa un módulo registrado
- **THEN** Escudo muestra captura, canal disponible y BLE, Cebo muestra servicios, WiFi y MQTT, y Sanitizador muestra pasarela, enlace y clientes disponibles.

#### Scenario: Configuración y enlaces degradados

- **WHEN** falta configuración necesaria o falla un enlace, servicio o la transición
- **THEN** la pantalla presenta el diagnóstico aplicable y distingue datos ausentes de valores cero.

#### Scenario: Reintento y recuperación de enlaces en Cebo

- **WHEN** el gestor de conectividad programa otro intento de Wi-Fi, búsqueda del broker o conexión MQTT
- **THEN** la OLED indica el reintento correspondiente.
- **AND** al recuperarse el enlace desaparece su diagnóstico y permanece visible cualquier fallo de servicio vigente.

#### Scenario: IPv4 vigente de Cebo en la OLED

- **WHEN** la vista normal de Cebo muestra Wi-Fi conectada, STA tiene una IPv4 y la cuarta línea no muestra un diagnóstico o aviso de emparejamiento
- **THEN** la cuarta línea muestra `IP x.x.x.x` completa, incluso mientras MQTT busca el broker o conecta.
- **AND** al cambiar la IPv4 por DHCP se muestra la nueva dirección, y al perder la concesión o Wi-Fi se retira la anterior.
- **AND** el emparejamiento y la vista de alertas conservan su prioridad.

### Requirement: Última alerta real en OLED

El firmware SHALL mostrar el módulo, tipo y tiempo disponible de la última alerta real de módulo confirmada por el journal. SHALL presentar automáticamente un resumen temporal al llegar una alerta, volver al estado y permitir la consulta periódica sin teléfono.

#### Scenario: Consulta sin teléfono

- **WHEN** la OLED está disponible y el dispositivo opera sin teléfono
- **THEN** alterna el estado con SIN ALERTAS o la última alerta real, aunque esta proceda de un modo anterior.
- **AND** una nueva alerta confirmada se muestra temporalmente con UTC del evento, edad del arranque actual u hora desconocida.

#### Scenario: Recuperación y filtrado

- **WHEN** el journal contiene alertas retenidas junto a eventos informativos, del sistema o simulados
- **THEN** se recupera la alerta real elegible más reciente por cursor.

#### Scenario: Prioridad del código local

- **WHEN** el usuario abre el emparejamiento con la pulsación larga y se solicita un código durante una alerta
- **THEN** se prioriza el código, el emparejamiento exige confirmación local y después vuelve la consulta normal.
- **AND** el gesto corto conserva la rotación de perfiles y el largo no provoca una segunda acción corta.
