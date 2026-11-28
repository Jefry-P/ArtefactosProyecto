#pragma once
// Sanitizador (Persona 2). Encargo A — sentinel-sanitizador-auditoria.
// 1.1: módulo con los siete hooks y petición STA al gestor del núcleo.
// 1.2: red de salida persistida en NVS oficial, restaurada sin conectar.
// Pasarela/NAT, DNS, DoH y auditoría real llegan en sus incrementos; mientras
// tanto el estado los anuncia como no disponibles.
#include "../../sentinel_api/include/module_api.hpp"
namespace sentinel::sanitizador {
class Sanitizador final : public Module {
  ModuleContext *context = nullptr;
  bool active = false;
  // Copia propia y acotada de la última red aceptada (RAM + NVS).
  UpstreamConfig upstream = {};
  bool has_upstream = false;
  const char *link = "disconnected"; // V2LinkState
  // system.status pendiente de publicar (p. ej. error de lectura NVS).
  const char *diagnostic = nullptr;
  bool request_sta(const UpstreamConfig &);
  void restore();
  void configure_upstream(const ModuleCommand &, ModuleReply &);
  void radio_event(const RadioEvent &);
  void flush_event();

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
