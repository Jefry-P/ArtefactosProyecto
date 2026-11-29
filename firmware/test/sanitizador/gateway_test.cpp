// Prueba de host del encargo B (pasarela): validación del AP, subredes,
// contadores por trama, paginación de clientes, persistencia y ciclo de la
// pasarela. No acredita radio, DHCP, NAT ni tráfico reales.
#include "../../SentinelNode/src/sanitizador/include/ap_store.hpp"
#include "../../SentinelNode/src/sanitizador/include/sanitizador.hpp"
#include "stubs/nvs.h"
#include "dns_server_stub.hpp"
#include "traffic_stub.hpp"
#include <cstdio>
#include <cstring>
#include <string>
using namespace sentinel;
using namespace sentinel::sanitizador;

static int failures = 0;
#define CHECK(c)                                                               \
  do {                                                                         \
    if (!(c)) {                                                                \
      std::fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c);         \
      ++failures;                                                              \
    }                                                                          \
  } while (0)

static uint32_t ip(const char *t) {
  uint32_t v = 0;
  parse_ipv4(t, v);
  return v;
}
static bool ap_ok(const char *json) {
  ApConfig c;
  auto a = cJSON_Parse(json);
  bool ok = parse_ap_config(a, c);
  cJSON_Delete(a);
  return ok;
}

struct FakeResources final : ModuleResources {
  bool ap_up = false, nat = false, nat_ok = true, ap_ok = true;
  int upstream_calls = 0, stop_ap_calls = 0;
  ApConfig last_ap;
  RadioEvent queue[16];
  size_t head = 0, tail = 0;
  void push(RadioEvent e) {
    queue[tail] = e;
    tail = (tail + 1) % 16;
  }
  bool set_channel(uint8_t) override { return false; }
  bool scan_passive() override { return false; }
  size_t scan_results(ScanNetwork *, size_t) override { return 0; }
  bool capture(bool) override { return false; }
  bool configure_upstream(const UpstreamConfig &) override {
    ++upstream_calls;
    return true;
  }
  bool configure_ap(const ApConfig &c) override {
    last_ap = c;
    ap_up = ap_ok;
    return ap_ok;
  }
  bool napt(bool on) override {
    if (on && (!ap_up || !nat_ok))
      return false;
    nat = on;
    return true;
  }
  bool stop_ap() override {
    ++stop_ap_calls;
    nat = false;
    ap_up = false;
    return true;
  }
  esp_netif_obj *sta_netif() const override { return nullptr; }
  esp_netif_obj *ap_netif() const override { return nullptr; }
  bool poll(RadioEvent &e) override {
    if (head == tail)
      return false;
    e = queue[head];
    head = (head + 1) % 16;
    return true;
  }
  uint64_t dropped() const override { return 0; }
};
struct FakeContext final : ModuleContext {
  FakeResources radio;
  uint64_t now = 1000;
  std::string last_event, last_details, last_metrics;
  int metrics = 0;
  uint64_t now_ms() const override { return now; }
  ModuleResources &resources() override { return radio; }
  bool emit_event(const char *n, const char *, const char *d, bool) override {
    last_event = n;
    last_details = d;
    return true;
  }
  bool publish_metrics(uint32_t, const char *v) override {
    ++metrics;
    last_metrics = v;
    return true;
  }
};
static ModuleReply command(Module &m, const char *op, const char *args) {
  ModuleReply r;
  auto a = cJSON_Parse(args);
  m.handle({op, a, "cmd-gw"}, r);
  cJSON_Delete(a);
  return r;
}
static bool is(const ModuleReply &r, const char *e) {
  return r.error && !strcmp(r.error, e);
}
static std::string field(const Module &m, const char *path1,
                         const char *path2 = nullptr) {
  ModuleSnapshot s;
  m.snapshot(s);
  auto j = cJSON_Parse(s.state);
  auto v = cJSON_GetObjectItemCaseSensitive(j, path1);
  if (path2)
    v = cJSON_GetObjectItemCaseSensitive(v, path2);
  std::string out = cJSON_IsString(v)   ? v->valuestring
                    : cJSON_IsNumber(v) ? std::to_string(int(v->valuedouble))
                                        : "?";
  cJSON_Delete(j);
  return out;
}
static RadioEvent got_ip(const char *addr, const char *mask) {
  RadioEvent e;
  e.kind = RadioEvent::Kind::GotIp;
  strcpy(e.upstream_ssid, "LAB");
  e.ipv4 = ip(addr);
  e.netmask = ip(mask);
  return e;
}
static RadioEvent client(RadioEvent::Kind k, uint8_t last) {
  RadioEvent e;
  e.kind = k;
  uint8_t mac[6] = {0x02, 0, 0, 0, 0, last};
  memcpy(e.peer, mac, 6);
  return e;
}
static void save(const char *dir, const char *name, const char *text) {
  if (!dir)
    return;
  std::string path = std::string(dir) + "/" + name;
  if (auto f = std::fopen(path.c_str(), "w")) {
    std::fputs(text, f);
    std::fclose(f);
  }
}
static const char *Ap = "{\"ssid\":\"Sentinel_Secure\",\"wifi_password\":"
                        "\"example-only\",\"ipv4\":\"192.168.50.1\","
                        "\"netmask\":\"255.255.255.0\"}";

int main(int argc, char **argv) {
  const char *out = argc > 1 ? argv[1] : nullptr;

  // ------------------------------------------------ direcciones y subredes
  char text[16];
  format_ipv4(ip("192.168.50.1"), text);
  CHECK(!strcmp(text, "192.168.50.1"));
  uint32_t v;
  CHECK(!parse_ipv4("256.1.1.1", v) && !parse_ipv4("1.2.3", v) &&
        !parse_ipv4("1.2.3.4x", v));
  unsigned prefix;
  CHECK(valid_netmask(ip("255.255.255.0"), prefix) && prefix == 24);
  CHECK(!valid_netmask(ip("255.0.255.0"), prefix));
  CHECK(subnets_overlap(ip("192.168.50.1"), ip("255.255.255.0"),
                        ip("192.168.50.77"), ip("255.255.255.0")));
  CHECK(subnets_overlap(ip("192.168.50.1"), ip("255.255.255.0"),
                        ip("192.168.0.10"), ip("255.255.0.0"))); // /16 contiene
  CHECK(!subnets_overlap(ip("192.168.50.1"), ip("255.255.255.0"),
                         ip("192.168.1.10"), ip("255.255.255.0")));

  // ------------------------------------------------ validación del AP
  CHECK(ap_ok(Ap));
  CHECK(!ap_ok("{\"ssid\":\"S\",\"wifi_password\":\"short\",\"ipv4\":"
               "\"192.168.50.1\",\"netmask\":\"255.255.255.0\"}")); // <8
  CHECK(!ap_ok("{\"ssid\":\"S\",\"wifi_password\":\"example-only\",\"ipv4\":"
               "\"8.8.8.1\",\"netmask\":\"255.255.255.0\"}")); // pública
  CHECK(!ap_ok("{\"ssid\":\"S\",\"wifi_password\":\"example-only\",\"ipv4\":"
               "\"192.168.50.0\",\"netmask\":\"255.255.255.0\"}")); // red
  CHECK(!ap_ok("{\"ssid\":\"S\",\"wifi_password\":\"example-only\",\"ipv4\":"
               "\"192.168.50.255\",\"netmask\":\"255.255.255.0\"}")); // bcast
  CHECK(!ap_ok("{\"ssid\":\"S\",\"wifi_password\":\"example-only\",\"ipv4\":"
               "\"10.0.0.1\",\"netmask\":\"255.0.0.0\"}")); // /8 demasiado amplia

  // ------------------------------------------------ contadores por trama
  uint8_t frame[64] = {};
  frame[12] = 0x08;
  frame[13] = 0x00;
  frame[14] = 0x45;
  frame[16] = 0x00;
  frame[17] = 60; // IPv4 total length = 60
  CHECK(ipv4_frame_bytes(frame, sizeof(frame)) == 60);
  frame[13] = 0x06; // ARP
  CHECK(ipv4_frame_bytes(frame, sizeof(frame)) == 0);
  CHECK(ipv4_frame_bytes(frame, 10) == 0);

  ClientTable table;
  uint8_t a[6] = {0x02, 0, 0, 0, 0, 0x0a}, b[6] = {0x02, 0, 0, 0, 0, 0x0b};
  CHECK(table.add(a, 1) && table.add(b, 1) && table.count() == 2);
  table.count_upload(a, 100);
  table.count_download(a, 300);
  table.count_download(b, 7);
  uint8_t unknown[6] = {0x02, 0, 0, 0, 0, 0xff};
  table.count_upload(unknown, 999); // cliente no registrado: se ignora
  CHECK(table.total_upload() == 100 && table.total_download() == 307);

  // ------------------------------------------------ páginas de clientes
  char page[1600];
  CHECK(clients_page_json(table, nullptr, 4, page, sizeof(page)));
  CHECK(std::strstr(page, "\"clients\":[]")); // sin lease DHCP no se listan
  table.find(a)->ipv4 = ip("192.168.50.2");
  table.find(b)->ipv4 = ip("192.168.50.3");
  table.find(a)->rssi = -40;
  table.find(a)->rssi_known = true;
  CHECK(clients_page_json(table, nullptr, 1, page, sizeof(page)));
  CHECK(std::strstr(page, "\"mac\":\"02:00:00:00:00:0a\"") &&
        std::strstr(page, "\"more\":true") &&
        std::strstr(page, "\"next\":\"02:00:00:00:00:0a\""));
  save(out, "clients_page1.json", page);
  CHECK(clients_page_json(table, "02:00:00:00:00:0a", 1, page, sizeof(page)));
  CHECK(std::strstr(page, "\"mac\":\"02:00:00:00:00:0b\"") &&
        std::strstr(page, "\"rssi\":null") &&
        std::strstr(page, "\"rssi_reason\":\"not_available\"") &&
        std::strstr(page, "\"more\":false"));
  save(out, "clients_page2.json", page);
  CHECK(!clients_page_json(table, nullptr, 5, page, sizeof(page))); // >4
  DnsStats dns_stats;
  dns_stats.queries = 5;
  dns_stats.blocked = 1;
  dns_stats.latency_known = true;
  dns_stats.latency_ms = 42;
  CHECK(gateway_metrics_json(table, dns_stats, page, sizeof(page)));
  CHECK(std::strstr(page, "\"dns_queries\":5") &&
        std::strstr(page, "\"dns_latency_ms\":42"));
  save(out, "metrics.json", page);
  table.remove(a);
  CHECK(table.count() == 1 && table.total_upload() == 0);

  // ------------------------------------------------ persistencia del AP
  fake_nvs::reset();
  ApConfig saved;
  CHECK(load_ap(saved) == ApLoad::Missing);

  // ------------------------------------------------ ciclo de la pasarela
  FakeContext ctx;
  Sanitizador m;
  CHECK(m.init(ctx) && m.start());
  CHECK(field(m, "gateway_status") == "stopped");
  CHECK(field(m, "ap", "status") == "stopped");
  CHECK(field(m, "dns", "status") == "stopped"); // DNS solo con la pasarela
  CHECK(field(m, "doh", "status") == "stopped"); // DoH solo con la pasarela

  CHECK(is(command(m, "sanitizador.gateway_start", "{}"), "invalid_state"));
  CHECK(!command(m, "sanitizador.configure_ap", Ap).error);
  CHECK(load_ap(saved) == ApLoad::Loaded &&
        !strcmp(saved.ssid, "Sentinel_Secure")); // commit antes de confirmar
  CHECK(is(command(m, "sanitizador.gateway_start", "{}"),
           "upstream_unavailable"));
  CHECK(!command(m, "sanitizador.configure_upstream",
                 "{\"ssid\":\"LAB\",\"wifi_password\":\"example-only\"}")
             .error);

  // Arranque: AP+DHCP ya, NAT al obtener IP upstream sin solapamiento.
  CHECK(!command(m, "sanitizador.gateway_start", "{}").error);
  CHECK(ctx.radio.ap_up && traffic_stub::attached);
  CHECK(field(m, "gateway_status") == "starting");
  CHECK(field(m, "nat", "status") == "starting");
  // DNS local atado a la IP del AP desde el arranque de la pasarela.
  CHECK(field(m, "dns", "status") == "running" &&
        dns_server_stub::ip == ip("192.168.50.1"));
  CHECK(is(command(m, "sanitizador.configure_ap", Ap), "busy"));
  CHECK(is(command(m, "sanitizador.configure_upstream",
                   "{\"ssid\":\"OTRA\",\"wifi_password\":\"\"}"),
           "busy"));
  ctx.radio.push(got_ip("192.168.1.20", "255.255.255.0"));
  m.tick(ctx.now);
  // Enruta (NAT running) pero sin DoH configurado no se anuncia protegida.
  CHECK(field(m, "gateway_status") == "degraded" && ctx.radio.nat);
  CHECK(field(m, "doh", "status") == "error");
  CHECK(field(m, "nat", "status") == "running");
  CHECK(ctx.metrics >= 1);
  save(out, "state_running.json", [&] {
    static ModuleSnapshot s;
    m.snapshot(s);
    return s.state;
  }());

  // Cliente: asociación, lease DHCP, tráfico y listado.
  traffic_stub::lease_ipv4 = ip("192.168.50.2");
  ctx.radio.push(client(RadioEvent::Kind::ApClientConnected, 0x21));
  ctx.now += 2500;
  m.tick(ctx.now);
  CHECK(field(m, "client_count") == "1");
  uint8_t c21[6] = {0x02, 0, 0, 0, 0, 0x21};
  traffic_stub::table->count_upload(c21, 1200);
  traffic_stub::table->count_download(c21, 4800);
  auto r = command(m, "sanitizador.clients", "{\"after\":null,\"limit\":4}");
  CHECK(!r.error && std::strstr(r.result, "\"ipv4\":\"192.168.50.2\"") &&
        std::strstr(r.result, "\"ipv4_upload_bytes\":1200") &&
        std::strstr(r.result, "\"ipv4_download_bytes\":4800") &&
        std::strstr(r.result, "\"rssi\":-48"));
  save(out, "clients_result.json", r.result);
  CHECK(is(command(m, "sanitizador.clients", "{\"after\":null,\"limit\":9}"),
           "invalid_args"));

  // Cae el upstream: el AP sigue y el estado lo refleja (upstream).
  RadioEvent down;
  down.kind = RadioEvent::Kind::Disconnected;
  ctx.radio.push(down);
  m.tick(ctx.now);
  CHECK(field(m, "gateway_status") == "degraded" && ctx.radio.ap_up);
  CHECK(field(m, "upstream") == "connecting");
  ctx.radio.push(got_ip("192.168.1.20", "255.255.255.0"));
  m.tick(ctx.now);
  CHECK(field(m, "upstream") == "connected" && ctx.radio.nat);

  // Parada explícita: NAT, hooks y AP fuera; clientes transitorios borrados.
  CHECK(!command(m, "sanitizador.gateway_stop", "{}").error);
  CHECK(!ctx.radio.ap_up && !ctx.radio.nat && !traffic_stub::attached);
  CHECK(field(m, "gateway_status") == "stopped" &&
        field(m, "client_count") == "0");
  CHECK(field(m, "dns", "status") == "stopped" && !dns_server_stub::alive);

  // Upstream en la misma subred que el AP: nunca se enruta.
  CHECK(!command(m, "sanitizador.gateway_start", "{}").error);
  ctx.radio.push(got_ip("192.168.50.9", "255.255.255.0"));
  m.tick(ctx.now);
  CHECK(field(m, "gateway_status") == "error" && !ctx.radio.nat &&
        !ctx.radio.ap_up);
  CHECK(ctx.last_event == "system.status" &&
        std::strstr(ctx.last_details.c_str(), "subnet_conflict"));
  // Con esa subred upstream conocida, configure_ap lo rechaza de entrada.
  CHECK(is(command(m, "sanitizador.configure_ap", Ap), "subnet_conflict"));

  ctx.radio.nat_ok = false;
  ctx.radio.push(got_ip("192.168.1.20", "255.255.255.0"));
  m.tick(ctx.now);
  CHECK(!command(m, "sanitizador.gateway_start", "{}").error);
  m.tick(ctx.now);
  CHECK(field(m, "gateway_status") == "error" && !ctx.radio.ap_up &&
        !traffic_stub::attached && !dns_server_stub::alive);
  ctx.radio.nat_ok = true;

  // Salir del modo con la pasarela activa suelta los hooks.
  ctx.radio.push(got_ip("192.168.1.20", "255.255.255.0"));
  m.tick(ctx.now);
  CHECK(!command(m, "sanitizador.gateway_start", "{}").error);
  m.tick(ctx.now);
  CHECK(traffic_stub::attached);
  m.request_stop();
  CHECK(m.stopped() && !traffic_stub::attached);

  // Reinicio: se restaura la configuración del AP sin encender nada.
  {
    Sanitizador boot;
    FakeContext fresh;
    CHECK(boot.init(fresh) && boot.start());
    CHECK(!fresh.radio.ap_up && fresh.radio.upstream_calls == 0);
    CHECK(field(boot, "gateway_status") == "stopped");
    CHECK(!command(boot, "sanitizador.gateway_start", "{}").error); // ya tiene AP
    CHECK(fresh.radio.ap_up && !strcmp(fresh.radio.last_ap.ssid,
                                       "Sentinel_Secure"));
    boot.request_stop();
  }

  std::puts(failures ? "sanitizador gateway_test: FAIL"
                     : "sanitizador gateway_test: PASS");
  return failures ? 1 : 0;
}
