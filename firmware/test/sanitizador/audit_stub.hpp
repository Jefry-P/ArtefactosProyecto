#pragma once
#include "../../SentinelNode/src/sanitizador/include/audit.hpp"
namespace audit_stub {
extern sentinel::sanitizador::DnsOutcome dns;
extern sentinel::sanitizador::HttpOutcome https, portal;
extern bool spawn_ok, defer;
extern int runs;
void finish_deferred();
} // namespace audit_stub
