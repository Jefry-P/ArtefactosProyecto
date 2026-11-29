#pragma once
#include <algorithm>
#include <cstdint>
#include <ctime>

namespace sentinel::sanitizador {
// Calendar order in UTC, including seconds, without local-time conversion.
inline int64_t calendar_stamp(int year, int month, int day, int hour, int min,
                              int sec) {
  const int64_t date = int64_t(year) * 10000 + month * 100 + day;
  return date * 1000000 + hour * 10000 + min * 100 + sec;
}

inline int64_t utc_stamp(bool confirmed_this_boot, time_t epoch) {
  std::tm utc{};
  if (!confirmed_this_boot || epoch < 1735689600 || !gmtime_r(&epoch, &utc))
    return 0;
  return calendar_stamp(utc.tm_year + 1900, utc.tm_mon + 1, utc.tm_mday,
                        utc.tm_hour, utc.tm_min, utc.tm_sec);
}

struct CertificateWindow {
  int64_t first = 0, last = INT64_MAX;
  template <typename Date> void include(const Date &from, const Date &to) {
    first = std::max(first, calendar_stamp(from.year, from.mon, from.day,
                                           from.hour, from.min, from.sec));
    last = std::min(
        last, calendar_stamp(to.year, to.mon, to.day, to.hour, to.min, to.sec));
  }
  bool valid(int64_t utc) const {
    return first > 0 && first <= utc && utc <= last;
  }
};
} // namespace sentinel::sanitizador
