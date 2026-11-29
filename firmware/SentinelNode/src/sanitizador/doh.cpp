#include "include/doh.hpp"
#include <cstring>
namespace sentinel::sanitizador {
namespace {
bool host_char(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
         (c >= '0' && c <= '9') || c == '-' || c == '.';
}
} // namespace

bool doh_endpoint_valid(const char *url) {
  size_t n = url ? strnlen(url, DohMaxEndpoint + 1) : 0;
  if (n < 9 || n > DohMaxEndpoint || strncmp(url, "https://", 8))
    return false;
  const char *p = url + 8, *end = url + n;
  // Host: nombre DNS o IPv6 entre corchetes (IPv4 literal es un nombre válido).
  const char *host = p;
  if (*p == '[') {
    ++p;
    while (p < end && *p != ']') {
      char c = *p;
      if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
            (c >= 'A' && c <= 'F') || c == ':'))
        return false;
      ++p;
    }
    if (p >= end || p == host + 1)
      return false;
    ++p; // ']'
  } else {
    while (p < end && host_char(*p))
      ++p;
    if (p == host || host[0] == '.' || host[0] == '-' || p[-1] == '.' ||
        p[-1] == '-')
      return false;
  }
  if (p < end && *p == ':') { // puerto 1–65535
    ++p;
    unsigned port = 0, digits = 0;
    while (p < end && *p >= '0' && *p <= '9' && digits < 6) {
      port = port * 10 + unsigned(*p - '0');
      ++p;
      ++digits;
    }
    if (!digits || digits > 5 || port < 1 || port > 65535)
      return false;
  }
  if (p == end)
    return true;
  if (*p != '/')
    return false; // incluye '@' (credenciales), '?' y '#'
  for (; p < end; ++p) {
    char c = *p;
    if (c <= 0x20 || c >= 0x7F || c == '?' || c == '#' || c == '@')
      return false; // sin query, fragmento ni credenciales
  }
  return true;
}

bool doh_ca_valid(const char *pem) {
  size_t n = pem ? strnlen(pem, DohMaxCa + 1) : 0;
  if (n < 1 || n > DohMaxCa)
    return false;
  const char *begin = strstr(pem, "-----BEGIN CERTIFICATE-----");
  const char *finish = begin ? strstr(begin, "-----END CERTIFICATE-----")
                             : nullptr;
  return finish && doh_ca_parses(pem);
}

bool parse_doh_config(const cJSON *args, DohConfig &out) {
  auto endpoint = cJSON_GetObjectItemCaseSensitive(args, "endpoint");
  auto ca = cJSON_GetObjectItemCaseSensitive(args, "ca_certificate");
  if (!cJSON_IsString(endpoint) || !cJSON_IsString(ca) ||
      !doh_endpoint_valid(endpoint->valuestring) ||
      !doh_ca_valid(ca->valuestring))
    return false;
  DohConfig c;
  strcpy(c.endpoint, endpoint->valuestring);
  strcpy(c.ca, ca->valuestring);
  out = c;
  return true;
}

bool doh_content_type_ok(const char *v) {
  static const char want[] = "application/dns-message";
  if (!v)
    return false;
  while (*v == ' ')
    ++v;
  size_t n = sizeof(want) - 1;
  for (size_t i = 0; i < n; ++i) {
    char c = v[i];
    if (c >= 'A' && c <= 'Z')
      c = char(c - 'A' + 'a');
    if (c != want[i])
      return false;
  }
  char next = v[n];
  return next == 0 || next == ';' || next == ' ';
}

size_t doh_probe_query(uint8_t *out, size_t capacity) {
  static const uint8_t probe[] = {0, 0, 1, 0, 0, 1, 0, 0, 0, 0, 0, 0,
                                  0, 0, 2, 0, 1}; // ". IN NS", RD
  if (capacity < sizeof(probe))
    return 0;
  memcpy(out, probe, sizeof(probe));
  return sizeof(probe);
}

void DohCore::configure(const DohConfig &c) {
  std::lock_guard<std::mutex> g(lock);
  for (size_t i = 0; i < QueueSize; ++i)
    if (used[i] && jobs[i].probe)
      used[i] = false;
  probe_outstanding = false;
  config = c;
  has_config = true;
  ++generation; // los trabajadores recrean su cliente TLS
  state = Health::Starting;
  backoff = DohMinRetryMs;
  retry_at = last_probe = 0;
}

bool DohCore::configured() const {
  std::lock_guard<std::mutex> g(lock);
  return has_config;
}

void DohCore::start() {
  std::lock_guard<std::mutex> g(lock);
  ++generation;
  active = true;
  state = Health::Starting;
  backoff = DohMinRetryMs;
  retry_at = last_probe = 0;
  probe_outstanding = false;
  reported_healthy = true;
}

void DohCore::stop() {
  std::lock_guard<std::mutex> g(lock);
  active = false;
  for (auto &u : used)
    u = false;
  probe_outstanding = false;
}

bool DohCore::running() const {
  std::lock_guard<std::mutex> g(lock);
  return active;
}

bool DohCore::ready() const {
  std::lock_guard<std::mutex> g(lock);
  if (!active || !has_config)
    return false;
  // Tras un fallo se espera (1–30 s); mientras, SERVFAIL inmediato.
  return state != Health::Error || doh_now_ms() >= retry_at;
}

bool DohCore::enqueue(uint32_t ticket, bool probe, const uint8_t *q,
                      size_t len, uint64_t now) {
  if (!q || len < DnsHeaderBytes || len > DnsMaxQuery)
    return false;
  for (size_t i = 0; i < QueueSize; ++i)
    if (!used[i]) {
      used[i] = true;
      jobs[i] = Job{};
      jobs[i].ticket = ticket;
      jobs[i].probe = probe;
      memcpy(jobs[i].query, q, len);
      jobs[i].len = len;
      jobs[i].queued_ms = now;
      return true;
    }
  return false;
}

bool DohCore::submit(uint32_t ticket, const uint8_t *q, size_t len) {
  {
    std::lock_guard<std::mutex> g(lock);
    if (!active || !has_config || ticket == ProbeTicket ||
        !enqueue(ticket, false, q, len, doh_now_ms()))
      return false;
  }
  doh_transport_wake();
  return true;
}

bool DohCore::take(Job &out, DohConfig &cfg, uint32_t &gen) {
  std::lock_guard<std::mutex> g(lock);
  if (!active || !has_config)
    return false;
  size_t best = QueueSize;
  for (size_t i = 0; i < QueueSize; ++i)
    if (used[i] && (best == QueueSize || jobs[i].queued_ms < jobs[best].queued_ms))
      best = i;
  if (best == QueueSize)
    return false;
  out = jobs[best];
  out.generation = generation;
  used[best] = false;
  cfg = config;
  gen = generation;
  return true;
}

bool DohCore::finish(const Job &job, UpstreamStatus status, uint64_t now) {
  std::lock_guard<std::mutex> g(lock);
  if (!active || job.generation != generation)
    return false;
  if (job.probe)
    probe_outstanding = false;
  if (status == UpstreamStatus::Ok) {
    state = Health::Running;
    backoff = DohMinRetryMs;
    return true;
  }
  state = Health::Error; // protección degradada, se informa en el estado
  retry_at = now + backoff;
  backoff = backoff * 2 > DohMaxRetryMs ? DohMaxRetryMs : backoff * 2;
  return true;
}

void DohCore::tick() {
  std::lock_guard<std::mutex> g(lock);
  uint64_t now = doh_now_ms();
  if (!active || !has_config || probe_outstanding)
    return;
  bool due = state == Health::Starting ||
             (state == Health::Error && now >= retry_at);
  if (!due || (last_probe && now - last_probe < DohMinRetryMs))
    return;
  uint8_t q[32];
  size_t n = doh_probe_query(q, sizeof(q));
  if (enqueue(ProbeTicket, true, q, n, now)) {
    probe_outstanding = true;
    last_probe = now;
    doh_transport_wake();
  }
}

DohCore::Health DohCore::health() const {
  std::lock_guard<std::mutex> g(lock);
  return state;
}

bool DohCore::take_transition(bool &healthy) {
  std::lock_guard<std::mutex> g(lock);
  if (!active)
    return false;
  bool now_healthy = state != Health::Error;
  if (now_healthy == reported_healthy)
    return false;
  reported_healthy = now_healthy;
  healthy = now_healthy;
  return true;
}

uint32_t DohCore::retry_ms() const {
  std::lock_guard<std::mutex> g(lock);
  return backoff;
}
} // namespace sentinel::sanitizador
