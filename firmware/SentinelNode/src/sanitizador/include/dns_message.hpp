#pragma once
// Mensajes DNS (encargo C, tarea 1.1). Lógica pura, sin sockets: se prueba
// en host. Solo lo necesario para atender un cliente del AP: una pregunta por
// consulta, compresión sin ciclos y respuestas de error/caché coherentes.
#include <cstddef>
#include <cstdint>
namespace sentinel::sanitizador {
constexpr size_t DnsHeaderBytes = 12;
constexpr size_t DnsMaxQuery = 1232;     // consulta de cliente aceptada
constexpr size_t DnsMaxResponse = 4096;  // respuesta upstream/caché aceptada
constexpr size_t DnsMaxUdpPlain = 512;   // cliente sin EDNS
constexpr size_t DnsMaxName = 253;       // texto, sin punto final
enum : uint8_t {
  RcodeNoError = 0, RcodeFormErr = 1, RcodeServFail = 2, RcodeNxDomain = 3,
  RcodeNotImp = 4, RcodeRefused = 5
};
struct DnsQuestion {
  char name[DnsMaxName + 1] = {}; // minúsculas, sin punto final; raíz = ""
  uint16_t qtype = 0, qclass = 0;
  size_t end = 0;                 // offset tras la pregunta en el mensaje
};
enum class DnsParse { Ok, Short, Malformed, NotQuery };
struct DnsQuery {
  uint16_t id = 0;
  bool recursion_desired = false;
  uint16_t edns_udp = 0; // 0 sin EDNS
  DnsQuestion question;
};

// Nombre en `off`, siguiendo punteros solo hacia atrás (sin ciclos) y con
// longitud total <= 255 octetos. Avanza `off` tras el nombre original.
bool dns_read_name(const uint8_t *msg, size_t len, size_t &off,
                   char *out, size_t capacity);
// Salta un nombre sin decodificarlo (mismas reglas).
bool dns_skip_name(const uint8_t *msg, size_t len, size_t &off);
// Consulta de cliente: QR=0, OPCODE=0, TC=0, QD=1, AN=0, NS=0, AR<=1 (OPT).
DnsParse dns_parse_query(const uint8_t *msg, size_t len, DnsQuery &out);
// Respuesta mínima (cabecera + pregunta original) con el rcode dado. Si la
// pregunta no se pudo leer, QD=0. Devuelve bytes escritos o 0.
size_t dns_build_error(const uint8_t *query, size_t query_len,
                       const DnsQuery *parsed, uint8_t rcode, uint8_t *out,
                       size_t capacity);
// Igual que error NoError pero con TC=1: el cliente debe repetir por TCP.
size_t dns_build_truncated(const uint8_t *query, const DnsQuery &parsed,
                           uint8_t *out, size_t capacity);
// Respuesta upstream: ID esperado, QR=1, misma pregunta y estructura válida.
// Devuelve rcode y el TTL mínimo de las RR (0 si no hay ninguna cacheable).
bool dns_check_response(const uint8_t *msg, size_t len, uint16_t id,
                        const DnsQuestion &question, uint8_t &rcode,
                        uint32_t &min_ttl);
// Reescribe ID y resta `elapsed_s` a cada TTL (mínimo 0). Exige estructura
// válida; no toca la OPT.
bool dns_rewrite(uint8_t *msg, size_t len, uint16_t id, uint32_t elapsed_s);
// Nombre aceptado por el contrato v2 (LDH en minúsculas) para eventos.
bool dns_contract_domain(const char *name);
} // namespace sentinel::sanitizador
