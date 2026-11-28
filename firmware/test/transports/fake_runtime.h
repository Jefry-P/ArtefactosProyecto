#pragma once
#include "NetworkClient.h"
#include <atomic>
#include <deque>
#include <mutex>
#include <string>
#include <vector>
struct FakeState {
  std::mutex lock;
  std::vector<std::vector<unsigned char>> sent;
  std::vector<std::string> diagnostics;
  std::deque<unsigned char> incoming;
  std::vector<unsigned char> retained_packet;
  bool fail_buffers = false;
  bool fail_queue = false, fail_dns = false, no_dns_memory = false;
  bool fail_connect = false, no_connack = false, no_puback = false;
  bool inject_retained = false;
  int task_result = 1, init_result = 0;
  unsigned char suback_code = 1;
  std::atomic<bool> gate{false}, entered{false};
  unsigned closes = 0;
  std::string actual_ip;
};
extern FakeState server;
void wait_worker_idle();
void shutdown_worker();
void reset_peer();
