#include "Arduino.h"
#include "esp_err.h"
#include "fake_runtime.h"
#include "include/mqtt_transport.h"
#include "wolfMQTT.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
using sentinel::MqttTransport;
static std::string artifact_dir = "/tmp/sentinel-transport-tests/";
static MqttTransport transport;
std::atomic<int> ups{0}, downs{0}, errors{0}, messages{0};
std::atomic<bool> got_retained{false};
void state(bool up, bool error) {
  if (up)
    ++ups;
  else
    ++downs;
  if (error)
    ++errors;
}
void message(const char *p, size_t n, bool retain) {
  assert(std::string(p, n) == "{\"fixture\":true}");
  got_retained = retain;
  ++messages;
}
std::string load(const std::string &p) {
  std::ifstream f(p, std::ios::binary);
  return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}
void wait_for(const std::function<bool()> &fn) {
  uint32_t end = millis() + 5000;
  while (!fn()) {
    assert((int32_t)(end - millis()) > 0);
    delay(1);
  }
}
MqttTransport::Config config(const char *host = "sentinel.test") {
  MqttTransport::Config c;
  snprintf(c.host, sizeof(c.host), "%s", host);
  strcpy(c.client_id, "node-probe");
  strcpy(c.commands, "sentinel/v2/nodes/probe/commands");
  strcpy(c.availability, "sentinel/v2/nodes/probe/availability");
  return c;
}
void prepare() {
  assert(transport.stopped());
  wait_worker_idle();
  reset_peer();
  ups = downs = errors = messages = 0;
  got_retained = false;
  server.no_puback = false;
  server.inject_retained = false;
  server.gate = false;
}
void expect_diagnostics(std::initializer_list<std::string> lines) {
#if SENTINEL_SERIAL_TEST_DISPLAY
  assert(server.diagnostics == std::vector<std::string>(lines));
#else
  (void)lines;
  assert(server.diagnostics.empty());
#endif
}
std::string diagnostic(const char *stage, int code, bool allocation = false) {
  return std::string("[P1 MQTT] stage=") + stage + " code=" + std::to_string(code) +
         (allocation ? " internal_largest=12345\n" : "\n");
}
void fail_session(const MqttTransport::Config &c) {
  assert(transport.start(c));
  wait_for([] { return transport.stopped(); });
  wait_worker_idle();
  assert(ups == 0 && errors == 1 && !transport.connected());
}
void save_frames(const char *name) {
  std::ofstream f(artifact_dir + name + ".hex");
  for (auto &frame : server.sent) {
    for (unsigned char b : frame) {
      char x[3];
      snprintf(x, sizeof(x), "%02x", b);
      f << x;
    }
    f << '\n';
  }
}
void success(const char *name, const MqttTransport::Config &c) {
  prepare();
  server.inject_retained = true;
  assert(transport.start(c));
  wait_for([] { return ups == 1 && messages == 1; });
  assert(got_retained && !server.actual_ip.empty());
  const char payload[] = "{\"stable_event\":\"fixture-1\"}";
  assert(transport.enqueue("sentinel/v2/nodes/probe/events", payload,
                           strlen(payload), 1, false));
  wait_for([] {
    std::lock_guard<std::mutex> l(server.lock);
    for (auto &p : server.sent)
      if ((p[0] >> 4) == 3)
        return true;
    return false;
  });
  transport.request_stop();
  wait_for([] { return transport.stopped(); });
  wait_worker_idle();
  assert(errors == 0);
  expect_diagnostics({});
  save_frames(name);
  printf("%s: TCP anonymous session, MQTT5/QoS1/retained input/stop PASS\n",
         name);
}
int main(int argc, char **argv) {
  prepare();
  server.fail_buffers = true;
  assert(!transport.init(state, message));
  expect_diagnostics({diagnostic("alloc_buffers", ESP_ERR_NO_MEM, true)});
  prepare();
  server.fail_queue = true;
  assert(!transport.init(state, message));
  assert(!server.entered && server.sent.empty());
  expect_diagnostics({diagnostic("alloc_queue", ESP_ERR_NO_MEM, true)});
  prepare();
  assert(transport.init(state, message));
  std::string r = argc > 1 ? std::string(argv[1]) + "/"
                           : "/tmp/sentinel-transport-tests/fixtures/",
              f = r;
  if (argc > 2)
    artifact_dir = std::string(argv[2]) + "/";
  auto retained = load(r + "retained-command.bin");
  server.retained_packet.assign(retained.begin(), retained.end());
  auto tcp = config();
  auto invalid = tcp; invalid.host[0] = 0;
  assert(!transport.start(invalid));
  invalid = tcp; invalid.port = 0;
  assert(!transport.start(invalid));
  assert(!server.entered && server.sent.empty());
  expect_diagnostics({diagnostic("uri", ESP_ERR_INVALID_ARG),
                      diagnostic("uri", ESP_ERR_INVALID_ARG)});
  prepare();
  server.task_result = -1;
  assert(!transport.start(tcp) && transport.stopped());
  assert(!server.entered && server.sent.empty());
  expect_diagnostics({diagnostic("task_create", -1)});
  prepare();
  server.init_result = MQTT_CODE_ERROR_MEMORY;
  fail_session(tcp);
  assert(!server.entered && server.sent.empty());
  expect_diagnostics({diagnostic("wolfmqtt_init", MQTT_CODE_ERROR_MEMORY, true)});
  prepare();
  server.fail_dns = true;
  fail_session(tcp);
  assert(!server.entered && server.sent.empty());
  expect_diagnostics({diagnostic("resolve", MQTT_CODE_ERROR_NETWORK)});
  prepare();
  server.no_dns_memory = true;
  fail_session(tcp);
  assert(!server.entered && server.sent.empty());
  expect_diagnostics({diagnostic("resolve", MQTT_CODE_ERROR_MEMORY, true)});
  puts("URI/queue/task/wolfMQTT init/resolution failures before TCP PASS");
  prepare(); server.fail_connect = true;
  fail_session(tcp);
  assert(server.entered && server.sent.empty());
  expect_diagnostics({diagnostic("tcp", MQTT_CODE_ERROR_NETWORK)});
  prepare();
  server.no_connack = true;
  fail_session(tcp);
  assert(server.entered && server.sent.size() == 1 && server.sent[0][0] >> 4 == 1);
  expect_diagnostics({diagnostic("connect", MQTT_CODE_ERROR_TIMEOUT)});
  prepare();
  server.suback_code = 0x80;
  fail_session(tcp);
  assert(server.entered && server.sent.size() == 2 && server.sent[1][0] >> 4 == 8);
  expect_diagnostics({diagnostic("subscribe", MQTT_CODE_ERROR_SUBSCRIBE_REJECTED)});
  puts("TCP failure, missing CONNACK and denied SUBSCRIBE distinguished PASS");
  success("valid-DNS", tcp);
  success("valid-IPv4", config("192.0.2.1"));
  success("valid-IPv6", config("2001:db8::1"));
  prepare();
  server.gate = true;
  assert(transport.start(tcp));
  wait_for([] { return server.entered.load(); });
  transport.request_stop();
  assert(transport.stopping() && !transport.stopped());
  server.gate = false;
  wait_for([] { return transport.stopped(); });
  wait_worker_idle();
  assert(server.sent.empty());
  expect_diagnostics({});
  puts("cancel during I/O: supervisor calls return, pending until worker ACK, "
       "no CONNECT after cancel PASS");
  prepare();
  server.no_puback = true;
  assert(transport.start(tcp));
  wait_for([] { return ups == 1; });
  const char payload[] = "{\"stable_event\":\"replay-1\"}";
  assert(transport.enqueue("sentinel/v2/nodes/probe/events", payload,
                           strlen(payload), 1, false));
  wait_for([] { return transport.stopped(); });
  wait_worker_idle();
  save_frames("before-reconnect");
  assert(errors == 1);
  server.no_puback = false;
  server.incoming.clear();
  server.sent.clear();
  assert(transport.start(tcp));
  wait_for([] {
    std::lock_guard<std::mutex> l(server.lock);
    for (auto &p : server.sent)
      if ((p[0] >> 4) == 3)
        return true;
    return false;
  });
  delay(10);
  transport.request_stop();
  wait_for([] { return transport.stopped(); });
  wait_worker_idle();
  save_frames("after-reconnect");
  puts("unacknowledged QoS1: pending payload replayed after fresh "
       "authenticated session PASS");
  // Restart at the public stop boundary, without waiting for the worker
  // to re-enter its notification wait. Every wakeup must survive that race.
  prepare();
  for (unsigned i = 0; i < 32; ++i) {
    assert(transport.start(tcp));
    transport.request_stop();
    wait_for([] { return transport.stopped(); });
  }
  assert(downs == 32 && errors == 0);
  shutdown_worker();
}
