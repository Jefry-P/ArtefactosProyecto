// Cliente DoH real (RFC 8484, POST application/dns-message). Solo ESP32; en
// host se enlaza un stub. La verificación TLS nunca se desactiva: solo se
// confía en la CA configurada y se exige hora válida.
#if defined(ESP_PLATFORM)
#include "include/doh_transport.hpp"
#include "include/dns_server.hpp"
#include "include/certificate_time.hpp"
#include "../sentinel_api/include/module_api.hpp"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_timer.h"
#include "esp_tls_errors.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "mbedtls/ssl.h"
#include "mbedtls/x509_crt.h"
#include <atomic>
#include <cstring>
#include <ctime>
#include <strings.h>
namespace sentinel::sanitizador {
namespace {
constexpr uint32_t StackBytes = 10240;         // handshake TLS

struct Worker {
  TaskHandle_t task = nullptr;
  bool caps = false; // pila creada con xTaskCreate...WithCaps
  std::atomic<bool> done{true};
  esp_http_client_handle_t client = nullptr;
  mbedtls_x509_crt trust{};
  CertificateWindow window;
  uint32_t gen = 0;
  bool reused = false; // la conexión ya sirvió una respuesta
  DohConfig cfg;       // vigente mientras exista `client` (cert_pem apunta aquí)
  DohConfig next;
  DohCore::Job job;
  uint8_t body[DnsMaxResponse] = {};
  size_t body_len = 0;
  bool overflow = false;
  char ctype[64] = {};
};
DohCore *core = nullptr;
const ModuleContext *clock_source = nullptr;
// esp_http_client invokes crt_bundle_attach synchronously on the TLS worker.
thread_local Worker *tls_worker = nullptr;

int check_dates(void *arg, mbedtls_x509_crt *cert, int, uint32_t *flags) {
  auto &w = *static_cast<Worker *>(arg);
  w.window.include(cert->valid_from, cert->valid_to);
  if (!w.window.valid(utc_stamp(clock_source->utc_confirmed(), time(nullptr))))
    *flags |= MBEDTLS_X509_BADCERT_OTHER;
  return 0; // preserve all chain and hostname errors from mbedTLS
}

esp_err_t attach_trust(void *config) {
  auto *ssl = static_cast<mbedtls_ssl_config *>(config);
  auto &w = *tls_worker;
  w.window = {};
  mbedtls_ssl_conf_ca_chain(ssl, &w.trust, nullptr);
  mbedtls_ssl_conf_authmode(ssl, MBEDTLS_SSL_VERIFY_REQUIRED);
  mbedtls_ssl_conf_verify(ssl, check_dates, &w);
  return ESP_OK;
}
Worker *workers[DohWorkers] = {};
SemaphoreHandle_t wake = nullptr;
std::atomic<bool> stopping{false};

esp_err_t on_event(esp_http_client_event_t *e) {
  auto *w = static_cast<Worker *>(e->user_data);
  if (e->event_id == HTTP_EVENT_ON_HEADER && e->header_key &&
      e->header_value && !strcasecmp(e->header_key, "Content-Type")) {
    strncpy(w->ctype, e->header_value, sizeof(w->ctype) - 1);
    w->ctype[sizeof(w->ctype) - 1] = 0;
  } else if (e->event_id == HTTP_EVENT_ON_DATA && e->data && e->data_len > 0) {
    size_t n = size_t(e->data_len);
    if (w->body_len + n > sizeof(w->body))
      w->overflow = true; // respuesta mayor que 4096: se rechaza entera
    else {
      memcpy(w->body + w->body_len, e->data, n);
      w->body_len += n;
    }
  }
  return ESP_OK;
}

void drop_client(Worker &w) {
  if (w.client) {
    esp_http_client_close(w.client);
    esp_http_client_cleanup(w.client);
  }
  mbedtls_x509_crt_free(&w.trust);
  w.client = nullptr;
  w.reused = false;
}

bool make_client(Worker &w) {
  esp_http_client_config_t c = {};
  c.url = w.cfg.endpoint;
  mbedtls_x509_crt_init(&w.trust);
  if (mbedtls_x509_crt_parse(&w.trust, reinterpret_cast<const uint8_t *>(w.cfg.ca),
                             strlen(w.cfg.ca) + 1) != 0) {
    mbedtls_x509_crt_free(&w.trust);
    return false;
  }
  c.crt_bundle_attach = attach_trust; // only the operator's CA
  c.method = HTTP_METHOD_POST;
  c.timeout_ms = int(DohTimeoutMs);
  c.disable_auto_redirect = true;
  c.buffer_size = 1024;
  c.buffer_size_tx = 512;
  c.event_handler = on_event;
  c.user_data = &w;
  c.keep_alive_enable = true;
  w.client = esp_http_client_init(&c);
  if (!w.client) {
    mbedtls_x509_crt_free(&w.trust);
    return false;
  }
  esp_http_client_set_header(w.client, "Content-Type",
                             "application/dns-message");
  esp_http_client_set_header(w.client, "Accept", "application/dns-message");
  return true;
}

bool x509_error(int code) { // -0x2000..-0x2FFF: errores X.509 de mbedTLS
  return code <= -0x2000 && code > -0x3000;
}

UpstreamStatus post(Worker &w) {
  // Sin hora válida la vigencia del certificado no es verificable.
  auto utc = utc_stamp(clock_source->utc_confirmed(), time(nullptr));
  if (!utc || (w.reused && !w.window.valid(utc))) {
    drop_client(w);
    return UpstreamStatus::TlsError;
  }
  DnsQuery question;
  if (dns_parse_query(w.job.query, w.job.len, question) != DnsParse::Ok)
    return UpstreamStatus::InvalidResponse;
  for (int attempt = 0; attempt < 2; ++attempt) {
    if (stopping)
      return UpstreamStatus::Unavailable;
    if (!w.client && !make_client(w))
      return UpstreamStatus::Unavailable;
    w.body_len = 0;
    w.overflow = false;
    w.ctype[0] = 0;
    esp_http_client_set_post_field(
        w.client, reinterpret_cast<const char *>(w.job.query), int(w.job.len));
    int64_t start = esp_timer_get_time();
    esp_err_t err = esp_http_client_perform(w.client);
    uint32_t elapsed = uint32_t((esp_timer_get_time() - start) / 1000);
    if (err == ESP_OK) {
      uint8_t rcode = 0;
      uint32_t ttl = 0;
      // Estado HTTP, tipo, tamaño y coherencia DNS (ID 0 y misma pregunta).
      if (esp_http_client_get_status_code(w.client) != 200 || w.overflow ||
          !doh_content_type_ok(w.ctype) ||
          !dns_check_response(w.body, w.body_len, 0, question.question, rcode,
                              ttl) || (w.job.probe && rcode != 0)) {
        drop_client(w);
        return UpstreamStatus::InvalidResponse;
      }
      w.reused = true;
      return UpstreamStatus::Ok;
    }
    int tls_code = 0, tls_flags = 0;
    esp_err_t tls_err = esp_http_client_get_and_clear_last_tls_error(
        w.client, &tls_code, &tls_flags);
    bool was_reused = w.reused;
    drop_client(w); // la siguiente petición abre conexión nueva
    if (err == ESP_ERR_NO_MEM || tls_code == MBEDTLS_ERR_SSL_ALLOC_FAILED ||
        tls_err == ESP_ERR_MBEDTLS_SSL_SETUP_FAILED)
      return UpstreamStatus::Unavailable; // límite de memoria, no del destino
    // Certificado (cadena, nombre o fecha) o handshake fallido en conexión
    // nueva: fallo TLS cerrado, sin reintento ni alternativa en claro.
    if (tls_flags || x509_error(tls_code) ||
        (!was_reused && (tls_code || tls_err)))
      return UpstreamStatus::TlsError;
    if (elapsed >= DohTimeoutMs || err == ESP_ERR_HTTP_EAGAIN ||
        err == ESP_ERR_TIMEOUT)
      return UpstreamStatus::Timeout;
    // Conexión persistente cerrada por el servidor: un reintento limpio.
    if (!was_reused)
      return UpstreamStatus::Unavailable;
  }
  return UpstreamStatus::Unavailable;
}

void worker_main(void *arg) {
  Worker &w = *static_cast<Worker *>(arg);
  tls_worker = &w;
  while (!stopping) {
    uint32_t gen = 0;
    if (!core->take(w.job, w.next, gen)) {
      xSemaphoreTake(wake, pdMS_TO_TICKS(50));
      continue;
    }
    if (gen != w.gen) { // endpoint/CA nuevos: cliente TLS nuevo
      drop_client(w);
      w.cfg = w.next;
      w.gen = gen;
    }
    auto status = post(w);
    if (!core->finish(w.job, status, doh_now_ms()))
      status = UpstreamStatus::Unavailable;
    if (!w.job.probe)
      dns_server_complete(w.job.ticket, status, w.body,
                          status == UpstreamStatus::Ok ? w.body_len : 0);
    memset(w.job.query, 0, sizeof(w.job.query));
  }
  drop_client(w);
  w.done = true;
  vTaskSuspend(nullptr); // la libera doh_transport_stopped()
}
} // namespace

uint64_t doh_now_ms() { return uint64_t(esp_timer_get_time() / 1000); }

bool doh_ca_parses(const char *pem) {
  mbedtls_x509_crt crt;
  mbedtls_x509_crt_init(&crt);
  int r = mbedtls_x509_crt_parse(&crt, reinterpret_cast<const uint8_t *>(pem),
                                 strlen(pem) + 1);
  mbedtls_x509_crt_free(&crt);
  return r == 0;
}

void doh_transport_wake() {
  if (wake)
    xSemaphoreGive(wake);
}

bool doh_transport_start(DohCore &c, const ModuleContext &clock) {
  if (!doh_transport_stopped())
    return false; // parada anterior aún en curso
  if (!wake)
    wake = xSemaphoreCreateCounting(DohCore::QueueSize * 2, 0);
  if (!wake)
    return false;
  core = &c;
  clock_source = &clock;
  stopping = false;
  unsigned started = 0;
  for (auto &slot : workers) {
    if (!slot) {
      void *mem = heap_caps_malloc(sizeof(Worker),
                                   MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
      slot = mem ? new (mem) Worker() : nullptr;
    }
    if (!slot)
      continue;
    Worker &w = *slot;
    w.done = false;
    w.gen = 0;
    // Pila en PSRAM (permitido por el SDK): no consume RAM interna.
    w.caps = xTaskCreatePinnedToCoreWithCaps(
                 worker_main, "sanit_doh", StackBytes, &w,
                 tskIDLE_PRIORITY + 2, &w.task, tskNO_AFFINITY,
                 MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS;
    if (!w.caps &&
        xTaskCreatePinnedToCore(worker_main, "sanit_doh", StackBytes, &w,
                                tskIDLE_PRIORITY + 2, &w.task,
                                tskNO_AFFINITY) != pdPASS) {
      w.task = nullptr;
      w.done = true;
      continue;
    }
    ++started;
  }
  return started > 0;
}

void doh_transport_stop() {
  stopping = true;
  for (unsigned i = 0; wake && i < DohWorkers; ++i)
    xSemaphoreGive(wake);
}

bool doh_transport_stopped() {
  bool all = true;
  for (auto *w : workers) {
    if (!w || !w->task)
      continue;
    if (!w->done || eTaskGetState(w->task) != eSuspended) {
      all = false;
      continue;
    }
    if (w->caps)
      vTaskDeleteWithCaps(w->task);
    else
      vTaskDelete(w->task);
    w->task = nullptr;
  }
  return all;
}
} // namespace sentinel::sanitizador
#endif
