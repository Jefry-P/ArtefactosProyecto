#pragma once
#include "IPAddress.h"
#include "fake_runtime.h"
#include <atomic>
namespace sentinel {
class MqttDns {
public:
  enum class Result { Resolved, Failed, NoMemory };
  Result resolve(const char *, IPAddress &out, const std::atomic<bool> &cancel) {
    if (server.no_dns_memory)
      return Result::NoMemory;
    if (server.fail_dns || cancel)
      return Result::Failed;
    out.value = "192.0.2.1";
    return Result::Resolved;
  }
};
} // namespace sentinel
