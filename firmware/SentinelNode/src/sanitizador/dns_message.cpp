#include "include/dns_message.hpp"
#include <cstring>
namespace sentinel::sanitizador {
namespace {
uint16_t rd16(const uint8_t *p) { return uint16_t(p[0] << 8 | p[1]); }
uint32_t rd32(const uint8_t *p) {
  return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 |
         p[3];
}
void wr16(uint8_t *p, uint16_t v) {
  p[0] = uint8_t(v >> 8);
  p[1] = uint8_t(v);
}
void wr32(uint8_t *p, uint32_t v) {
  p[0] = uint8_t(v >> 24);
  p[1] = uint8_t(v >> 16);
  p[2] = uint8_t(v >> 8);
  p[3] = uint8_t(v);
}
constexpr uint16_t TypeOpt = 41;

// Recorre un nombre. Con `out` lo decodifica; sin él solo valida y salta.
bool walk_name(const uint8_t *msg, size_t len, size_t &off, char *out,
               size_t capacity) {
  size_t pos = off, wire = 0, written = 0;
  size_t limit = off; // los punteros deben ir estrictamente hacia atrás
  bool jumped = false;
  for (int labels = 0; labels < 128; ++labels) {
    if (pos >= len)
      return false;
    uint8_t c = msg[pos];
    if ((c & 0xC0) == 0xC0) {
      if (pos + 1 >= len)
        return false;
      size_t target = size_t(c & 0x3F) << 8 | msg[pos + 1];
      if (target >= limit)
        return false; // hacia delante o a sí mismo: posible ciclo
      if (!jumped)
        off = pos + 2;
      jumped = true;
      limit = target;
      pos = target;
      continue;
    }
    if (c & 0xC0)
      return false; // tipos de etiqueta extendidos (0x40/0x80) no admitidos
    wire += size_t(c) + 1;
    if (wire > 255)
      return false;
    if (c == 0) {
      if (!jumped)
        off = pos + 1;
      if (out) {
        if (written >= capacity)
          return false;
        out[written] = 0;
      }
      return true;
    }
    if (pos + 1 + c > len)
      return false;
    if (out) {
      if (written && written + 1 >= capacity)
        return false;
      if (written)
        out[written++] = '.';
      for (size_t i = 0; i < c; ++i) {
        uint8_t ch = msg[pos + 1 + i];
        // Imprimible sin espacio ni punto: el texto debe ser inequívoco.
        if (ch <= 0x20 || ch >= 0x7F || ch == '.')
          return false;
        if (ch >= 'A' && ch <= 'Z')
          ch = uint8_t(ch - 'A' + 'a');
        if (written + 1 >= capacity)
          return false;
        out[written++] = char(ch);
      }
    }
    pos += 1 + c;
  }
  return false;
}

// Valida RR desde `off`; con `rewrite` resta elapsed a los TTL.
bool walk_records(uint8_t *msg, const uint8_t *cmsg, size_t len, size_t off,
                  unsigned count, uint32_t &min_ttl, bool &any,
                  uint32_t elapsed) {
  for (unsigned i = 0; i < count; ++i) {
    if (!walk_name(cmsg, len, off, nullptr, 0) || off + 10 > len)
      return false;
    uint16_t type = rd16(cmsg + off);
    uint32_t ttl = rd32(cmsg + off + 4);
    uint16_t rdlen = rd16(cmsg + off + 8);
    if (off + 10 + rdlen > len)
      return false;
    if (type != TypeOpt) {
      if (ttl > 0x7FFFFFFF)
        ttl = 0; // RFC 2181: TTL con bit alto se trata como 0
      if (!any || ttl < min_ttl)
        min_ttl = ttl;
      any = true;
      if (msg)
        wr32(msg + off + 4, ttl > elapsed ? ttl - elapsed : 0);
    }
    off += 10 + rdlen;
  }
  return true;
}

bool walk_response(uint8_t *msg, const uint8_t *cmsg, size_t len,
                   const DnsQuestion *expect, uint32_t &min_ttl,
                   uint32_t elapsed) {
  if (len < DnsHeaderBytes || len > DnsMaxResponse)
    return false;
  if (!(cmsg[2] & 0x80) || (cmsg[2] & 0x78))
    return false; // debe ser respuesta a QUERY
  if (rd16(cmsg + 4) != 1)
    return false;
  size_t off = DnsHeaderBytes;
  char name[DnsMaxName + 1];
  if (!walk_name(cmsg, len, off, name, sizeof(name)) || off + 4 > len)
    return false;
  if (expect && (strcmp(name, expect->name) ||
                 rd16(cmsg + off) != expect->qtype ||
                 rd16(cmsg + off + 2) != expect->qclass))
    return false;
  off += 4;
  unsigned count = unsigned(rd16(cmsg + 6)) + rd16(cmsg + 8) + rd16(cmsg + 10);
  bool any = false;
  min_ttl = 0;
  if (!walk_records(msg, cmsg, len, off, count, min_ttl, any, elapsed))
    return false;
  if (!any)
    min_ttl = 0;
  return true;
}
} // namespace

bool dns_read_name(const uint8_t *msg, size_t len, size_t &off, char *out,
                   size_t capacity) {
  return out && capacity && walk_name(msg, len, off, out, capacity);
}

bool dns_skip_name(const uint8_t *msg, size_t len, size_t &off) {
  return walk_name(msg, len, off, nullptr, 0);
}

DnsParse dns_parse_query(const uint8_t *msg, size_t len, DnsQuery &out) {
  if (!msg || len < DnsHeaderBytes)
    return DnsParse::Short;
  if (len > DnsMaxQuery)
    return DnsParse::Malformed;
  out = DnsQuery{};
  out.id = rd16(msg);
  uint8_t flags = msg[2];
  if (flags & 0x80)
    return DnsParse::NotQuery; // es una respuesta: se descarta sin contestar
  out.recursion_desired = flags & 0x01;
  if ((flags & 0x78) || (flags & 0x02)) // OPCODE != QUERY o TC
    return DnsParse::Malformed;
  if (rd16(msg + 4) != 1 || rd16(msg + 6) || rd16(msg + 8) || rd16(msg + 10) > 1)
    return DnsParse::Malformed;
  size_t off = DnsHeaderBytes;
  if (!walk_name(msg, len, off, out.question.name, sizeof(out.question.name)) ||
      off + 4 > len)
    return DnsParse::Malformed;
  out.question.qtype = rd16(msg + off);
  out.question.qclass = rd16(msg + off + 2);
  off += 4;
  out.question.end = off;
  if (rd16(msg + 10) == 1) { // solo se admite una OPT (EDNS) en adicionales
    uint8_t root = off < len ? msg[off] : 1;
    if (root != 0 || off + 11 > len || rd16(msg + off + 1) != TypeOpt)
      return DnsParse::Malformed;
    uint16_t rdlen = rd16(msg + off + 9);
    if (off + 11 + rdlen != len)
      return DnsParse::Malformed;
    uint16_t size = rd16(msg + off + 3);
    out.edns_udp = size < DnsMaxUdpPlain ? uint16_t(DnsMaxUdpPlain) : size;
    off += 11 + rdlen;
  }
  if (off != len)
    return DnsParse::Malformed; // bytes sobrantes
  return DnsParse::Ok;
}

size_t dns_build_error(const uint8_t *query, size_t query_len,
                       const DnsQuery *parsed, uint8_t rcode, uint8_t *out,
                       size_t capacity) {
  if (!query || query_len < DnsHeaderBytes || !out)
    return 0;
  size_t qlen = parsed ? parsed->question.end - DnsHeaderBytes : 0;
  size_t total = DnsHeaderBytes + qlen;
  if (total > capacity)
    return 0;
  memcpy(out, query, 2); // ID
  out[2] = uint8_t(0x80 | (query[2] & 0x01)); // QR, OPCODE=0, RD copiado
  out[3] = uint8_t(0x80 | (rcode & 0x0F));    // RA
  wr16(out + 4, parsed ? 1 : 0);
  wr16(out + 6, 0);
  wr16(out + 8, 0);
  wr16(out + 10, 0);
  if (qlen)
    memcpy(out + DnsHeaderBytes, query + DnsHeaderBytes, qlen);
  return total;
}

size_t dns_build_truncated(const uint8_t *query, const DnsQuery &parsed,
                           uint8_t *out, size_t capacity) {
  size_t n = dns_build_error(query, parsed.question.end, &parsed,
                             RcodeNoError, out, capacity);
  if (n)
    out[2] |= 0x02; // TC
  return n;
}

bool dns_check_response(const uint8_t *msg, size_t len, uint16_t id,
                        const DnsQuestion &question, uint8_t &rcode,
                        uint32_t &min_ttl) {
  if (!msg || len < DnsHeaderBytes || rd16(msg) != id)
    return false;
  if (msg[2] & 0x02)
    return false; // DoH no debe truncar
  if (!walk_response(nullptr, msg, len, &question, min_ttl, 0))
    return false;
  rcode = msg[3] & 0x0F;
  return true;
}

bool dns_rewrite(uint8_t *msg, size_t len, uint16_t id, uint32_t elapsed_s) {
  uint32_t ttl;
  if (!msg || !walk_response(msg, msg, len, nullptr, ttl, elapsed_s))
    return false;
  wr16(msg, id);
  return true;
}

bool dns_contract_domain(const char *name) {
  size_t n = name ? strlen(name) : 0;
  if (n < 1 || n > DnsMaxName)
    return false;
  size_t label = 0;
  char prev = '.';
  for (size_t i = 0; i <= n; ++i) {
    char c = name[i];
    if (c == '.' || c == 0) {
      if (label == 0 || label > 63 || prev == '-')
        return false;
      label = 0;
      prev = '.';
      continue;
    }
    bool ldh = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-';
    if (!ldh || (label == 0 && c == '-'))
      return false;
    ++label;
    prev = c;
  }
  return true;
}
} // namespace sentinel::sanitizador
