// Servidor DNS real del AP. Solo ESP32; en host se enlaza un stub.
#if defined(ESP_PLATFORM)
#include "include/dns_server.hpp"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include <atomic>
#include <cstring>
namespace sentinel::sanitizador {
namespace {
constexpr size_t MaxTcp = 2;          // conexiones TCP en espera de DoH
constexpr int TcpReadTimeoutMs = 1500; // lectura acotada de una consulta TCP
constexpr size_t QueueDepth = DnsEngine::MaxPending + 2;
struct Completion {
  uint32_t ticket;
  UpstreamStatus status;
  uint16_t len;
  uint8_t *data; // heap; lo libera la tarea del servidor
};
struct Parked {
  int fd = -1;
};
struct Server {
  DnsEngine *engine = nullptr;
  uint32_t ip = 0, mask = 0; // orden de red
  int udp = -1, tcp = -1;
  Parked parked[MaxTcp];
  uint8_t *rx = nullptr, *tx = nullptr; // DnsMaxResponse + 2 cada uno
  QueueHandle_t done = nullptr;
  TaskHandle_t task = nullptr;
  bool caps = false; // pila en PSRAM (xTaskCreate...WithCaps)
  std::atomic<bool> stop{false}, running{false}, alive{false};
};
Server server;

uint64_t now_ms() { return uint64_t(esp_timer_get_time() / 1000); }

bool from_ap(uint32_t peer) { // cliente de la subred del AP, no el propio AP
  return (peer & server.mask) == (server.ip & server.mask) &&
         peer != server.ip;
}

bool send_all(int fd, const uint8_t *p, size_t n) {
  while (n) {
    int w = send(fd, p, n, 0);
    if (w <= 0)
      return false;
    p += w;
    n -= size_t(w);
  }
  return true;
}

bool recv_all(int fd, uint8_t *p, size_t n) {
  while (n) {
    int r = recv(fd, p, n, 0);
    if (r <= 0)
      return false; // cierre, error o timeout de lectura
    p += r;
    n -= size_t(r);
  }
  return true;
}

void reply_tcp(int fd, const uint8_t *data, size_t len) {
  uint8_t prefix[2] = {uint8_t(len >> 8), uint8_t(len)};
  if (len)
    send_all(fd, prefix, 2) && send_all(fd, data, len);
  close(fd);
}

void deliver(const DnsEngine::Delivery &d) {
  if (d.tcp) {
    for (auto &c : server.parked)
      if (c.fd >= 0 && uint64_t(c.fd) == d.transport) {
        reply_tcp(c.fd, server.tx, d.len);
        c.fd = -1;
      }
    return;
  }
  if (!d.len)
    return;
  sockaddr_in to = {};
  to.sin_family = AF_INET;
  to.sin_addr.s_addr = uint32_t(d.transport >> 16);
  to.sin_port = uint16_t(d.transport & 0xFFFF);
  sendto(server.udp, server.tx, d.len, 0, reinterpret_cast<sockaddr *>(&to),
         sizeof(to));
}

void handle_udp() {
  sockaddr_in from = {};
  socklen_t flen = sizeof(from);
  // Un byte más que el máximo: una consulta mayor se detecta y se rechaza.
  int n = recvfrom(server.udp, server.rx, DnsMaxQuery + 1, 0,
                   reinterpret_cast<sockaddr *>(&from), &flen);
  if (n <= 0 || !from_ap(from.sin_addr.s_addr))
    return;
  uint64_t transport =
      uint64_t(from.sin_addr.s_addr) << 16 | uint64_t(from.sin_port);
  size_t len = 0;
  auto r = server.engine->query(server.rx, size_t(n), from.sin_addr.s_addr,
                                transport, false, now_ms(), server.tx,
                                DnsMaxResponse, len);
  if (r == DnsEngine::Result::Reply && len)
    sendto(server.udp, server.tx, len, 0, reinterpret_cast<sockaddr *>(&from),
           flen);
}

void handle_tcp() {
  sockaddr_in from = {};
  socklen_t flen = sizeof(from);
  int fd = accept(server.tcp, reinterpret_cast<sockaddr *>(&from), &flen);
  if (fd < 0)
    return;
  Parked *slot = nullptr;
  for (auto &c : server.parked)
    if (c.fd < 0) {
      slot = &c;
      break;
    }
  if (!from_ap(from.sin_addr.s_addr) || !slot) {
    close(fd); // ajeno al AP o saturado
    return;
  }
  timeval tv = {TcpReadTimeoutMs / 1000, (TcpReadTimeoutMs % 1000) * 1000};
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
  uint8_t prefix[2];
  if (!recv_all(fd, prefix, 2)) {
    close(fd);
    return;
  }
  size_t want = size_t(prefix[0]) << 8 | prefix[1];
  if (want < DnsHeaderBytes || want > DnsMaxQuery ||
      !recv_all(fd, server.rx, want)) {
    close(fd);
    return;
  }
  size_t len = 0;
  auto r = server.engine->query(server.rx, want, from.sin_addr.s_addr,
                                uint64_t(fd), true, now_ms(), server.tx,
                                DnsMaxResponse, len);
  if (r == DnsEngine::Result::Pending) {
    slot->fd = fd; // espera al resolvedor (o al timeout del motor)
    return;
  }
  reply_tcp(fd, server.tx, r == DnsEngine::Result::Reply ? len : 0);
}

int open_socket(int type) {
  int fd = socket(AF_INET, type, type == SOCK_DGRAM ? IPPROTO_UDP : IPPROTO_TCP);
  if (fd < 0)
    return -1;
  int yes = 1;
  setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
  sockaddr_in addr = {};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(53);
  addr.sin_addr.s_addr = server.ip; // solo la IP del AP, nunca INADDR_ANY
  if (bind(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0 ||
      (type == SOCK_STREAM && listen(fd, 2) != 0)) {
    close(fd);
    return -1;
  }
  return fd;
}

void cleanup() {
  if (server.udp >= 0)
    close(server.udp);
  if (server.tcp >= 0)
    close(server.tcp);
  server.udp = server.tcp = -1;
  for (auto &c : server.parked)
    if (c.fd >= 0) {
      close(c.fd);
      c.fd = -1;
    }
  Completion c;
  while (server.done && xQueueReceive(server.done, &c, 0) == pdTRUE)
    heap_caps_free(c.data);
  if (server.engine)
    server.engine->reset();
}

void task(void *) {
  server.udp = open_socket(SOCK_DGRAM);
  server.tcp = open_socket(SOCK_STREAM);
  server.running = server.udp >= 0 && server.tcp >= 0;
  while (server.running && !server.stop) {
    fd_set readable;
    FD_ZERO(&readable);
    FD_SET(server.udp, &readable);
    FD_SET(server.tcp, &readable);
    int top = server.udp > server.tcp ? server.udp : server.tcp;
    timeval tv = {0, 50000}; // revisa parada, resultados y vencimientos
    int n = select(top + 1, &readable, nullptr, nullptr, &tv);
    if (n > 0 && FD_ISSET(server.udp, &readable))
      handle_udp();
    if (n > 0 && FD_ISSET(server.tcp, &readable))
      handle_tcp();
    Completion c;
    DnsEngine::Delivery d;
    while (xQueueReceive(server.done, &c, 0) == pdTRUE) {
      if (server.engine->complete(c.ticket, c.status, c.data, c.len, now_ms(),
                                  server.tx, DnsMaxResponse, d))
        deliver(d);
      heap_caps_free(c.data);
    }
    while (server.engine->expire(now_ms(), server.tx, DnsMaxResponse, d))
      deliver(d);
  }
  server.running = false;
  cleanup();
  server.alive = false;
  vTaskSuspend(nullptr); // la libera dns_server_stopped() (pila con caps)
}
} // namespace

bool dns_server_start(DnsEngine &engine, uint32_t ip, uint32_t mask) {
  // Parada anterior aún en curso (gateway_stop + gateway_start seguidos).
  for (int i = 0; i < 60 && server.alive && server.stop; ++i)
    vTaskDelay(pdMS_TO_TICKS(5));
  dns_server_stopped(); // libera la tarea anterior si ya terminó
  if (server.alive)
    return server.running && !server.stop;
  if (!server.rx)
    server.rx = static_cast<uint8_t *>(heap_caps_malloc(
        DnsMaxResponse + 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!server.tx)
    server.tx = static_cast<uint8_t *>(heap_caps_malloc(
        DnsMaxResponse + 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!server.done)
    server.done = xQueueCreate(QueueDepth, sizeof(Completion));
  if (!server.rx || !server.tx || !server.done)
    return false;
  Completion stale; // resultados tardíos de una ejecución anterior
  while (xQueueReceive(server.done, &stale, 0) == pdTRUE)
    heap_caps_free(stale.data);
  server.engine = &engine;
  server.ip = ip;
  server.mask = mask;
  server.stop = false;
  server.running = false;
  server.alive = true;
  // Pila en PSRAM: con AP+STA+NAT+BLE la RAM interna es escasa y la
  // necesitan Wi-Fi y los búferes DMA del AES de TLS.
  server.caps = xTaskCreatePinnedToCoreWithCaps(
                    task, "sanit_dns", 8192, nullptr, tskIDLE_PRIORITY + 3,
                    &server.task, tskNO_AFFINITY,
                    MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS;
  if (!server.caps &&
      xTaskCreatePinnedToCore(task, "sanit_dns", 8192, nullptr,
                              tskIDLE_PRIORITY + 3, &server.task,
                              tskNO_AFFINITY) != pdPASS) {
    server.task = nullptr;
    server.alive = false;
    return false;
  }
  // Espera breve a que los sockets queden atados para informar el estado.
  for (int i = 0; i < 20 && server.alive && !server.running; ++i)
    vTaskDelay(pdMS_TO_TICKS(5));
  return server.running;
}

void dns_server_stop() { server.stop = true; }
bool dns_server_running() { return server.running; }
bool dns_server_stopped() {
  if (server.alive)
    return false;
  if (server.task) { // terminada y suspendida: se libera su pila
    if (server.caps)
      vTaskDeleteWithCaps(server.task);
    else
      vTaskDelete(server.task);
    server.task = nullptr;
  }
  return true;
}

void dns_server_complete(uint32_t ticket, UpstreamStatus status,
                         const uint8_t *data, size_t len) {
  if (!server.alive || !server.done)
    return;
  Completion c = {ticket, status, 0, nullptr};
  if (status == UpstreamStatus::Ok && data && len &&
      len <= DnsMaxResponse) {
    c.data = static_cast<uint8_t *>(
        heap_caps_malloc(len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (c.data) {
      memcpy(c.data, data, len);
      c.len = uint16_t(len);
    } else
      c.status = UpstreamStatus::Unavailable;
  } else if (status == UpstreamStatus::Ok)
    c.status = UpstreamStatus::InvalidResponse;
  if (xQueueSend(server.done, &c, 0) != pdTRUE)
    heap_caps_free(c.data); // cola llena: el motor vencerá la consulta
}
} // namespace sentinel::sanitizador
#endif
