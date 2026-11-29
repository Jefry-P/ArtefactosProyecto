#pragma once
#include "../../SentinelNode/src/sanitizador/include/dns_engine.hpp"
namespace dns_server_stub {
extern bool bind_pending, start_ok, running, alive;
extern int starts, stops;
extern uint32_t ip, mask;
extern sentinel::sanitizador::DnsEngine *engine;
} // namespace dns_server_stub
