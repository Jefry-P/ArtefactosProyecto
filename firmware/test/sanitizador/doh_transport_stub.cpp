// Transporte DoH falso para pruebas de host: reloj controlable y ciclo de
// vida. Los trabajos se toman y terminan desde la prueba con DohCore.
#include "../../SentinelNode/src/sanitizador/include/doh_transport.hpp"
#include "doh_transport_stub.hpp"
namespace doh_transport_stub {
bool start_ok = true, ca_ok = true, alive = false;
int starts = 0, stops = 0, wakes = 0;
uint64_t now = 1000;
sentinel::sanitizador::DohCore *core = nullptr;
} // namespace doh_transport_stub
namespace sentinel::sanitizador {
uint64_t doh_now_ms() { return doh_transport_stub::now; }
bool doh_ca_parses(const char *) { return doh_transport_stub::ca_ok; }
void doh_transport_wake() { ++doh_transport_stub::wakes; }
bool doh_transport_start(DohCore &c, const ModuleContext &) {
  ++doh_transport_stub::starts;
  doh_transport_stub::core = &c;
  doh_transport_stub::alive = doh_transport_stub::start_ok;
  return doh_transport_stub::start_ok;
}
void doh_transport_stop() {
  ++doh_transport_stub::stops;
  doh_transport_stub::alive = false;
}
bool doh_transport_stopped() { return !doh_transport_stub::alive; }
} // namespace sentinel::sanitizador
