// Pruebas reales de la auditoría. Solo se compila para ESP32; en host la
// prueba enlaza un stub con resultados inyectados.
#if defined(ESP_PLATFORM)
#include "include/audit.hpp"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_tls_errors.h"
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
// 2025-01-01T00:00:00Z: antes de esto el reloj no es una referencia válida.
constexpr time_t ValidClockFloor = 1735689600;
constexpr size_t MaxBodyProbe = 256; // solo se cuentan bytes, no se guardan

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

HttpOutcome probe_http(const char *url) {
  HttpOutcome o;
  bool tls = !strncmp(url, "https://", 8);
  // Sin hora válida no se intenta "aprobar" HTTPS: la vigencia no es
  // verificable. Nunca se desactiva la verificación para obtener un ok.
  if (tls && time(nullptr) < ValidClockFloor) {
    o.kind = HttpOutcome::Kind::ClockUnknown;
    return o;
  }
  esp_http_client_config_t cfg = {};
  cfg.url = url;
  cfg.timeout_ms = AuditTimeoutMs;
  cfg.disable_auto_redirect = true; // una redirección es evidencia de portal
  cfg.buffer_size = 512;
  cfg.buffer_size_tx = 512;
  if (tls)
    cfg.crt_bundle_attach = esp_crt_bundle_attach; // cadena + hostname + fecha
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
    char *location = nullptr;
    o.location = esp_http_client_get_header(client, "Location", &location) ==
                     ESP_OK &&
                 location && *location;
    char scratch[64];
    while (o.body_bytes < MaxBodyProbe) {
      int n = esp_http_client_read(client, scratch, sizeof(scratch));
      if (n <= 0)
        break;
      o.body_bytes += size_t(n);
    }
    memset(scratch, 0, sizeof(scratch));
  } else {
    int tls_code = 0, tls_flags = 0;
    esp_err_t tls_err = esp_http_client_get_and_clear_last_tls_error(
        client, &tls_code, &tls_flags);
    o.elapsed_ms = elapsed_since(start);
    // Sin memoria para preparar TLS (mbedtls_ssl_setup -0x7F00): es un límite
    // del dispositivo, no evidencia sobre el certificado del destino.
    if (err == ESP_ERR_NO_MEM || tls_code == MBEDTLS_ERR_SSL_ALLOC_FAILED ||
        tls_err == ESP_ERR_MBEDTLS_SSL_SETUP_FAILED)
      o.kind = HttpOutcome::Kind::ResourceError;
    else if (tls && (tls_code || tls_flags))
      o.kind = HttpOutcome::Kind::TlsError;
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

void run_audit_probes(AuditProbes &p, const std::atomic<bool> &cancel) {
  p.dns = {};
  p.https = {};
  p.portal = {};
  if (cancel)
    return;
  p.dns = probe_dns(p.targets.dns_name);
  if (cancel)
    return;
  p.https = probe_http(p.targets.https_url);
  if (cancel)
    return;
  p.portal = probe_http(p.targets.portal_url);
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
