#pragma once
#include "core.h"

namespace sentinel {
struct OledFrame {
  static constexpr size_t Columns = 21;
  char lines[4][Columns + 1] = {};
};

struct OledPasskey {
  static constexpr uint64_t RenderTimeoutMs = 1000;
  enum class Decision { Wait, Discard, ConfirmOled, TrySerial };
  uint64_t deadline = 0;
  uint32_t ticket = 0, value = 0, session = 0;
  uint16_t connection = 0;
  Decision decision(uint64_t now, uint32_t active_session, bool window_open,
                    bool oled_ready, bool shown) const;
};

struct OledStatus {
  const Runtime &runtime;
  const cJSON *module = nullptr;
  const char *ble = nullptr;
  const char *wifi = nullptr;
  const char *mqtt = nullptr;
  const char *discovery = nullptr;
  const char *action_error = nullptr;
  uint32_t cebo_lan_ipv4 = 0;
  bool cebo_available = false;
  bool configured = false;
  bool configuration_error = false;
  bool journal_degraded = false;
  bool pair_window = false;
};

class OledView {
  uint64_t cursor = 0, uptime = 0, until = 0;
  const char *origin = nullptr, *type = nullptr;
  char utc[OledFrame::Columns + 1] = {};
  bool current_boot = false, new_alert = false, alert_view = false;

public:
  static constexpr uint64_t StatusMs = 12000;
  static constexpr uint64_t AlertMs = 5000;
  // El registro ya fue validado y confirmado por Journal.
  void observe(const cJSON &record, uint64_t sequence, bool live);
  bool show_alert(uint64_t now, bool pairing_code);
  OledFrame frame(const OledStatus &, uint64_t now) const;
};
} // namespace sentinel
