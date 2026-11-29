#include "fake_runtime.h"
#include "Arduino.h"
#include "driver/uart.h"
#include "esp_heap_caps.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "wolfMQTT.h"
#include <algorithm>
#include <arpa/inet.h>
#include <cassert>
#include <cstdlib>
#include <condition_variable>
#include <fstream>
FakeState server;
std::vector<std::thread> workers;
auto started = std::chrono::steady_clock::now();
uint32_t millis() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now() - started)
      .count();
}
void delay(unsigned ms) {
  std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}
struct FakeQueue {
  std::mutex lock;
  std::deque<std::vector<unsigned char>> items;
  size_t count, size;
};
void *heap_caps_malloc(size_t size, uint32_t caps) {
  assert(caps == (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  return server.fail_buffers ? nullptr : std::malloc(size);
}
void heap_caps_free(void *p) { std::free(p); }
QueueHandle_t xQueueCreateWithCaps(unsigned count, unsigned size, unsigned caps) {
  assert(count == 14 && caps == (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (server.fail_queue)
    return nullptr;
  auto *q = new FakeQueue;
  q->count = count;
  q->size = size;
  return q;
}
int xQueueSend(QueueHandle_t q, const void *p, unsigned) {
  std::lock_guard<std::mutex> l(q->lock);
  if (q->items.size() == q->count)
    return 0;
  q->items.emplace_back((const unsigned char *)p,
                        (const unsigned char *)p + q->size);
  return 1;
}
int xQueueReceive(QueueHandle_t q, void *p, unsigned) {
  std::lock_guard<std::mutex> l(q->lock);
  if (q->items.empty())
    return 0;
  memcpy(p, q->items.front().data(), q->size);
  q->items.pop_front();
  return 1;
}
void xQueueReset(QueueHandle_t q) {
  std::lock_guard<std::mutex> l(q->lock);
  q->items.clear();
}
void vQueueDelete(QueueHandle_t q) { delete q; }
namespace {
std::mutex task_lock;
std::condition_variable task_cv;
bool notified = false, waiting = false, worker_shutdown = false;
struct EndWorker {};
}
TaskHandle_t xTaskCreateStatic(void (*fn)(void *), const char *, unsigned size,
                               void *ctx, unsigned, StackType_t *stack, StaticTask_t *control) {
  assert(size == 8192 && stack && control);
  assert(reinterpret_cast<uintptr_t>(stack) % portBYTE_ALIGNMENT == 0);
  if (server.task_result != pdPASS)
    return nullptr;
  assert(workers.empty()); // One task across every stop/reconnect.
  workers.emplace_back([=] { try { fn(ctx); } catch (EndWorker &) {} });
  return control;
}
void xTaskNotifyGive(TaskHandle_t handle) {
  assert(handle);
  std::lock_guard<std::mutex> lock(task_lock);
  notified = true;
  task_cv.notify_all();
}
unsigned ulTaskNotifyTake(int clear, unsigned timeout) {
  assert(clear == pdTRUE && timeout == portMAX_DELAY);
  std::unique_lock<std::mutex> lock(task_lock);
  waiting = true;
  task_cv.notify_all();
  task_cv.wait(lock, [] { return notified || worker_shutdown; });
  if (worker_shutdown) throw EndWorker{};
  notified = waiting = false;
  return 1;
}
void wait_worker_idle() {
  if (workers.empty()) return;
  std::unique_lock<std::mutex> lock(task_lock);
  task_cv.wait(lock, [] { return waiting && !notified; });
}
void shutdown_worker() {
  {
    std::lock_guard<std::mutex> lock(task_lock);
    worker_shutdown = true;
    task_cv.notify_all();
  }
  for (auto &t : workers) t.join();
}
void reset_peer() {
  server.incoming.clear(); server.sent.clear(); server.closes = 0;
  server.entered = false; server.actual_ip.clear(); server.fail_connect = false;
  server.diagnostics.clear();
  server.fail_buffers = false;
  server.fail_queue = server.fail_dns = server.no_dns_memory = server.no_connack = false;
  server.task_result = pdPASS;
  server.init_result = MQTT_CODE_SUCCESS;
  server.suback_code = 1;
}
extern "C" int __real_MqttClient_Init(MqttClient *, MqttNet *, MqttMsgCb,
                                      byte *, int, byte *, int, int);
extern "C" int __wrap_MqttClient_Init(MqttClient *client, MqttNet *net,
                                      MqttMsgCb cb, byte *tx, int tx_len,
                                      byte *rx, int rx_len, int timeout) {
  if (server.init_result != MQTT_CODE_SUCCESS)
    return server.init_result;
  return __real_MqttClient_Init(client, net, cb, tx, tx_len, rx, rx_len, timeout);
}
bool uart_is_driver_installed(int port) { return port == UART_NUM_0; }
int uart_write_bytes(int port, const void *data, size_t size) {
  assert(port == UART_NUM_0);
  std::lock_guard<std::mutex> lock(server.lock);
  server.diagnostics.emplace_back(static_cast<const char *>(data), size);
  return size;
}
size_t heap_caps_get_largest_free_block(uint32_t caps) {
  assert(caps == (MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
  return 12345;
}
void NetworkClient::setTimeout(unsigned s) { assert(s == 1); }
int NetworkClient::connect(IPAddress ip, uint16_t port, int32_t timeout) {
  assert(port == 1883 && timeout == 1000);
  server.entered = true;
  while (server.gate) delay(1);
  server.actual_ip = ip.value;
  live = !server.fail_connect;
  return live;
}
int NetworkClient::available() {
  std::lock_guard<std::mutex> l(server.lock);
  return server.incoming.size();
}
int NetworkClient::read(uint8_t *out, size_t n) {
  std::lock_guard<std::mutex> l(server.lock);
  n = std::min({n, server.incoming.size(), size_t(3)});
  for (size_t i = 0; i < n; i++) {
    out[i] = server.incoming.front();
    server.incoming.pop_front();
  }
  return n;
}
static void append(const std::vector<unsigned char> &v) {
  for (auto x : v)
    server.incoming.push_back(x);
}
size_t NetworkClient::write(const uint8_t *p, size_t n) {
  assert(live);
  std::lock_guard<std::mutex> l(server.lock);
  server.sent.emplace_back(p, p + n);
  unsigned type = p[0] >> 4;
  size_t pos = 1;
  while (p[pos++] & 128) {
  };
  if (type == 1 && !server.no_connack)
    append({0x20, 3, 0, 0, 0});
  if (type == 8) {
    append({0x90, 4, p[pos], p[pos + 1], 0, server.suback_code});
    if (server.inject_retained)
      append(server.retained_packet);
  }
  if (type == 3 && ((p[0] >> 1) & 3)) {
    size_t topic = (p[pos] << 8) | p[pos + 1];
    pos += 2 + topic;
    if (!server.no_puback)
      append({0x40, 2, p[pos], p[pos + 1]});
  }
  if (type == 12)
    append({0xd0, 0});
  return n;
}
void NetworkClient::stop() {
  live = false;
  ++server.closes;
}
