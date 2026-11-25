#pragma once
// Sanitizador (Persona 2). Encargo A — sentinel-sanitizador-auditoria, tarea 1.1:
// módulo con los siete hooks de la API y petición STA al gestor del núcleo.
// Pasarela/NAT, DNS, DoH y auditoría real llegan en sus incrementos; mientras
// tanto el estado los anuncia como no disponibles.
#include "../../sentinel_api/include/module_api.hpp"
namespace sentinel::sanitizador {
class Sanitizador final : public Module {
  ModuleContext *context = nullptr;
  bool active = false;
  // Copia propia y acotada de la red de salida aceptada en este arranque.
  // Tarea 1.2 la sustituye por configuración persistida en NVS oficial.
  UpstreamConfig upstream = {};
  bool has_upstream = false;
  const char *link = "disconnected"; // V2LinkState
  bool request_sta();
  void configure_upstream(const ModuleCommand &, ModuleReply &);
  void radio_event(const RadioEvent &);

public:
  bool init(ModuleContext &) override;
  bool start() override;
  void request_stop() override;
  bool stopped() const override { return !active; }
  void handle(const ModuleCommand &, ModuleReply &) override;
  void tick(uint64_t) override;
  void snapshot(ModuleSnapshot &) const override;
};
} // namespace sentinel::sanitizador
extern "C" sentinel::Module *sentinel_sanitizador_module();
