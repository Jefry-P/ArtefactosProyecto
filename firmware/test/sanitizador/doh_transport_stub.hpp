#pragma once
#include "../../SentinelNode/src/sanitizador/include/doh.hpp"
#include <cstdint>
namespace doh_transport_stub {
extern bool start_ok, ca_ok, alive;
extern int starts, stops, wakes;
extern uint64_t now;
extern sentinel::sanitizador::DohCore *core;
} // namespace doh_transport_stub
