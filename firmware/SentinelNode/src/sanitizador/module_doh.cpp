// DoH del Sanitizador (encargo D): configuración por BLE con persistencia,
// trabajadores TLS ligados a la pasarela y estado de protección.
#include "include/dns_server.hpp"
#include "include/doh_store.hpp"
#include "include/doh_transport.hpp"
#include "include/psram.hpp"
#include "include/sanitizador.hpp"
#include <cstring>
namespace sentinel::sanitizador {
void Sanitizador::configure_doh(const ModuleCommand &cmd, ModuleReply &reply) {
  if (!doh) {
    reply.error = "resource_error";
    return;
  }
  DohConfig *next = psram_new<DohConfig>(); // ~1,8 KB fuera de la pila
  if (!next) {
    reply.error = "resource_error";
    return;
  }
  if (!parse_doh_config(cmd.args, *next))
    reply.error = "invalid_args"; // URL con credenciales/query o CA inválida
  else if (!save_doh(*next))
    reply.error = "resource_error"; // se conserva la configuración anterior
  else
    doh->configure(*next); // se aplica también con la pasarela en marcha
  psram_delete(next);
}

void Sanitizador::start_doh() {
  if (!doh)
    return;
  doh->start();
  doh_started = doh_transport_start(*doh, *context);
  if (!doh_started) {
    doh->stop();
    report("resource_error", "doh");
  }
}

void Sanitizador::stop_doh() {
  if (doh)
    doh->stop();
  doh_transport_stop(); // stopped() espera a que cierren su TLS
  doh_started = false;
}

void Sanitizador::tick_doh(uint64_t) {
  if (!doh || !doh_started || !gateway_active())
    return;
  doh->tick(); // sondeo al arrancar y tras cada espera de reintento
  bool healthy = false;
  if (doh->take_transition(healthy))
    // El estado ya muestra doh:error; el evento deja constancia del cambio.
    report(healthy ? "recovered" : "upstream_unavailable", "doh");
}

bool Sanitizador::dns_running() const {
  return dns && dns_state == Dns::Running && dns_server_running();
}

const char *Sanitizador::doh_status() const {
  if (!doh)
    return "unavailable";
  if (!gateway_active())
    return "stopped";
  // Pasarela en marcha sin endpoint configurado o sin trabajadores: la
  // resolución cifrada falta y se dice, no se oculta como "stopped".
  if (!doh->configured() || !doh_started)
    return "error";
  switch (doh->health()) {
  case DohCore::Health::Running:
    return "running";
  case DohCore::Health::Starting:
    return "starting";
  default:
    return "error";
  }
}
} // namespace sentinel::sanitizador
