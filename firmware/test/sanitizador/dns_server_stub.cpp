// Servidor DNS falso para pruebas de host: registra el ciclo de vida; las
// consultas se prueban directamente contra DnsEngine.
#include "../../SentinelNode/src/sanitizador/include/dns_server.hpp"
#include "dns_server_stub.hpp"
namespace dns_server_stub {
bool bind_pending = false, start_ok = true, running = false, alive = false;
int starts = 0, stops = 0;
uint32_t ip = 0, mask = 0;
sentinel::sanitizador::DnsEngine *engine = nullptr;
} // namespace dns_server_stub
namespace sentinel::sanitizador {
bool dns_server_start(DnsEngine &e, uint32_t ip, uint32_t mask) {
  ++dns_server_stub::starts;
  dns_server_stub::engine = &e;
  dns_server_stub::ip = ip;
  dns_server_stub::mask = mask;
  dns_server_stub::alive = dns_server_stub::start_ok;
  dns_server_stub::running = dns_server_stub::alive && !dns_server_stub::bind_pending;
  return dns_server_stub::start_ok;
}
void dns_server_stop() {
  ++dns_server_stub::stops;
  if (dns_server_stub::alive && dns_server_stub::engine)
    dns_server_stub::engine->reset();
  dns_server_stub::running = dns_server_stub::alive = false;
  dns_server_stub::engine = nullptr;
}
bool dns_server_running() { return dns_server_stub::running; }
bool dns_server_stopped() { return !dns_server_stub::alive; }
void dns_server_complete(uint32_t, UpstreamStatus, const uint8_t *, size_t) {}
} // namespace sentinel::sanitizador
