// Pruebas reales de la auditoría. Solo se compila para ESP32; en host la
// prueba enlaza un stub con resultados inyectados.
#if defined(ESP_PLATFORM)
#include "include/audit.hpp"
#include "include/certificate_time.hpp"
#include "../sentinel_api/include/module_api.hpp"
#include <HTTPClient.h>
#include <NetworkClientSecure.h>
#include "esp_http_client.h"
#include "mbedtls/ssl.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/netdb.h"
#include "lwip/sockets.h"
#include <cstring>
#include <ctime>
namespace sentinel::sanitizador {
namespace {


uint32_t elapsed_since(int64_t start_us) {
  int64_t ms = (esp_timer_get_time() - start_us) / 1000;
  return ms < 0 ? 0 : uint32_t(ms);
}
bool reserved_ipv4(uint32_t a) { // host order
  return (a >> 24) == 0 || (a >> 24) == 10 || (a >> 24) == 127 ||
         (a & 0xffff0000u) == 0xa9fe0000u ||  // 169.254/16
         (a & 0xfff00000u) == 0xac100000u ||  // 172.16/12
         (a & 0xffff0000u) == 0xc0a80000u ||  // 192.168/16
         (a & 0xffc00000u) == 0x64400000u;    // 100.64/10
}

DnsOutcome probe_dns(const char *name) {
  DnsOutcome o;
  o.ran = true;
  addrinfo hints = {}, *res = nullptr;
  hints.ai_family = AF_INET;
  hints.ai_socktype = SOCK_STREAM;
  int64_t start = esp_timer_get_time();
  int err = getaddrinfo(name, nullptr, &hints, &res);
  o.elapsed_ms = elapsed_since(start);
  if (err == 0 && res) {
    o.resolved = true;
    for (auto p = res; p; p = p->ai_next)
      if (p->ai_family == AF_INET) {
        auto in = reinterpret_cast<sockaddr_in *>(p->ai_addr);
        if (reserved_ipv4(ntohl(in->sin_addr.s_addr)))
          o.reserved_address = true;
      }
  }
  if (res)
    freeaddrinfo(res);
  return o;
}

// HTTPClient opens its transport with connect(host, port, timeout) before
// sending headers. Check the chain on that exact socket, including reconnects.
class AuditTlsClient final : public NetworkClientSecure {
  const ModuleContext &clock;
  const std::atomic<bool> &cancel;
  const int64_t started = esp_timer_get_time();

public:
  HttpOutcome::Kind failure = HttpOutcome::Kind::ConnectError;
  AuditTlsClient(const ModuleContext &context, const std::atomic<bool> &stop)
      : clock(context), cancel(stop) {
    useBuiltinCACertBundle();
    setHandshakeTimeout(AuditTimeoutMs / 1000);
  }
  bool within_deadline() const {
    return !cancel && elapsed_since(started) < AuditTimeoutMs;
  }
  int connect(const char *host, uint16_t port, int32_t timeout) override {
    if (!within_deadline())
      return 0;
    if (!NetworkClientSecure::connect(host, port, timeout)) {
      char msg[64];
      int err = lastError(msg, sizeof(msg));
      if (err == MBEDTLS_ERR_SSL_ALLOC_FAILED)
        failure = HttpOutcome::Kind::ResourceError;
      else if (err == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED)
        failure = HttpOutcome::Kind::TlsError;
      return 0;
    }
    if (mbedtls_ssl_get_verify_result(&sslclient->ssl_ctx) != 0) {
      failure = HttpOutcome::Kind::TlsError;
      stop();
      return 0;
    }
    CertificateWindow window;
    for (auto cert = getPeerCertificate(); cert; cert = cert->next)
      window.include(cert->valid_from, cert->valid_to);
    auto utc = utc_stamp(clock.utc_confirmed(), time(nullptr));
    if (window.valid(utc) && within_deadline())
      return 1;
    failure = utc ? HttpOutcome::Kind::TlsError : HttpOutcome::Kind::ClockUnknown;
    stop();
    return 0;
  }
  int available() override {
    return within_deadline() ? NetworkClientSecure::available() : 0;
  }
  uint8_t connected() override {
    return within_deadline() && NetworkClientSecure::connected();
  }
};

// For a portal only the distinction between an empty and nonempty body matters.
class BodyPresence final : public Stream {
public:
  bool nonempty = false;
  size_t write(const uint8_t *, size_t n) override {
    nonempty |= n != 0;
    return 0; // end the transfer after the first decoded bytes
  }
  size_t write(uint8_t) override { nonempty = true; return 0; }
  int available() override { return 0; }
  int read() override { return -1; }
  int peek() override { return -1; }
};

HttpOutcome probe_https(const char *url, bool portal, const ModuleContext &clock,
                        const std::atomic<bool> &cancel) {
  HttpOutcome out;
  if (!utc_stamp(clock.utc_confirmed(), time(nullptr))) {
    out.kind = HttpOutcome::Kind::ClockUnknown;
    return out;
  }
  int64_t start = esp_timer_get_time();
  AuditTlsClient socket(clock, cancel);
  HTTPClient http;
  http.setConnectTimeout(AuditTimeoutMs);
  http.setTimeout(AuditTimeoutMs);
  http.setReuse(false);
  http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
  if (!http.begin(socket, url)) {
    out.kind = HttpOutcome::Kind::ResourceError;
    return out;
  }
  out.status = http.GET();
  out.kind = out.status > 0 ? HttpOutcome::Kind::Response : socket.failure;
  if (portal && out.status >= 200 && out.status < 300 && out.status != 204) {
    int size = http.getSize();
    if (size >= 0)
      out.body_bytes = size;
    else {
      BodyPresence body;
      int n = http.writeToStream(&body);
      out.body_bytes = body.nonempty;
      if (!body.nonempty && n < 0)
        out.kind = HttpOutcome::Kind::ConnectError;
    }
  }
  out.elapsed_ms = elapsed_since(start);
  if (out.elapsed_ms >= AuditTimeoutMs)
    out.kind = HttpOutcome::Kind::Timeout;
  http.end();
  return out;
}

HttpOutcome probe_http_portal(const char *url) {
  HttpOutcome o;
  esp_http_client_config_t cfg = {};
  cfg.url = url;
  cfg.timeout_ms = AuditTimeoutMs;
  cfg.disable_auto_redirect = true; // una redirección es evidencia de portal
  cfg.buffer_size = 512;
  cfg.buffer_size_tx = 512;
  auto client = esp_http_client_init(&cfg);
  if (!client) {
    o.kind = HttpOutcome::Kind::ConnectError;
    return o;
  }
  int64_t start = esp_timer_get_time();
  esp_err_t err = esp_http_client_open(client, 0);
  if (err == ESP_OK && esp_http_client_fetch_headers(client) >= 0) {
    o.kind = HttpOutcome::Kind::Response;
    o.status = esp_http_client_get_status_code(client);
    if (o.status >= 200 && o.status < 300 && o.status != 204) {
      char byte;
      int n = esp_http_client_read(client, &byte, 1);
      if (n > 0)
        o.body_bytes = 1;
      else if (n < 0 || !esp_http_client_is_complete_data_received(client))
        o.kind = HttpOutcome::Kind::ConnectError;
    }
  } else {
    o.elapsed_ms = elapsed_since(start);
    if (err == ESP_ERR_NO_MEM)
      o.kind = HttpOutcome::Kind::ResourceError;
    else if (o.elapsed_ms >= AuditTimeoutMs || err == ESP_ERR_HTTP_EAGAIN ||
             err == ESP_ERR_TIMEOUT)
      o.kind = HttpOutcome::Kind::Timeout;
    else
      o.kind = HttpOutcome::Kind::ConnectError;
  }
  if (o.kind == HttpOutcome::Kind::Response)
    o.elapsed_ms = elapsed_since(start);
  esp_http_client_close(client);
  esp_http_client_cleanup(client);
  return o;
}
} // namespace

void run_audit_probes(AuditProbes &p, const std::atomic<bool> &cancel, const ModuleContext &clock) {
  p.dns = {};
  p.https = {};
  p.portal = {};
  if (cancel)
    return;
  p.dns = probe_dns(p.targets.dns_name);
  if (cancel)
    return;
  p.https = probe_https(p.targets.https_url, false, clock, cancel);
  if (cancel)
    return;
  p.portal = !strncmp(p.targets.portal_url, "https://", 8)
                 ? probe_https(p.targets.portal_url, true, clock, cancel)
                 : probe_http_portal(p.targets.portal_url);
}

namespace {
// Solo hay una auditoría a la vez (el módulo responde busy si no).
void (*task_entry)(void *) = nullptr;
void *task_arg = nullptr;
void trampoline(void *) {
  task_entry(task_arg);
  vTaskDelete(nullptr); // la tarea se libera sola al terminar
}
} // namespace

bool spawn_audit_task(void (*entry)(void *), void *arg) {
  task_entry = entry;
  task_arg = arg;
  // TLS necesita pila amplia; prioridad baja para no competir con BLE/radio.
  return xTaskCreatePinnedToCore(trampoline, "sanit_audit", 12288, nullptr,
                                 tskIDLE_PRIORITY + 1, nullptr,
                                 tskNO_AFFINITY) == pdPASS;
}
} // namespace sentinel::sanitizador
#endif
