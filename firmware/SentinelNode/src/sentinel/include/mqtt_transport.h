#pragma once
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <cstddef>
#include <cstdint>
namespace sentinel {
// Owns MQTT I/O in one worker. Supervisor calls never wait for sockets.
class MqttTransport {
public:
  static constexpr size_t MaxPayload = 2048;
  struct Config {
    char host[257] = {};
    char client_id[72] = {}, commands[160] = {}, availability[160] = {};
    uint16_t port = 1883;
  };
  using StateCallback = void (*)(bool connected, bool error);
  using MessageCallback = void (*)(const char *, size_t, bool retained);
  bool init(StateCallback, MessageCallback);
  bool start(const Config &);
  void request_stop();
  bool stopped() const;
  bool stopping() const;
  bool connected() const;
  bool enqueue(const char *topic, const char *payload, size_t, int qos,
               bool retained);

private:
  // The sole Network owner is static. Budget the internal task stack at link time.
  static constexpr size_t StackBytes = 8192;
  alignas(portBYTE_ALIGNMENT) StackType_t worker_stack[StackBytes / sizeof(StackType_t)];
  StaticTask_t worker_control;
  struct Impl;
  Impl *impl = nullptr; // Process lifetime, like the central Network owner.
};
} // namespace sentinel
