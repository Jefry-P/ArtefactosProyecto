#pragma once
#include "../../SentinelNode/src/sanitizador/include/gateway.hpp"
namespace traffic_stub {
extern bool attach_ok, attached;
extern int refreshes;
extern sentinel::sanitizador::ClientTable *table;
extern uint32_t lease_ipv4;
extern int8_t rssi;
} // namespace traffic_stub
