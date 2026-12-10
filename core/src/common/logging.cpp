#include "navasync/common/logging.hpp"

#include <atomic>
#include <iostream>
#include <mutex>

namespace navasync {
namespace {

std::atomic<int> g_level{static_cast<int>(LogLevel::kWarning)};
std::mutex g_sink_mutex;
LogSink g_sink;  // empty => default stderr sink

void defaultSink(LogLevel level, std::string_view component, std::string_view message) {
  std::cerr << "[navasync][" << toString(level) << "][" << component << "] " << message << '\n';
}

}  // namespace

std::string_view toString(LogLevel level) noexcept {
  switch (level) {
    case LogLevel::kTrace: return "trace";
    case LogLevel::kDebug: return "debug";
    case LogLevel::kInfo: return "info";
    case LogLevel::kWarning: return "warning";
    case LogLevel::kError: return "error";
    case LogLevel::kOff: return "off";
  }
  return "unknown";
}

void setLogLevel(LogLevel level) noexcept { g_level.store(static_cast<int>(level)); }

LogLevel logLevel() noexcept { return static_cast<LogLevel>(g_level.load()); }

bool isLogEnabled(LogLevel level) noexcept {
  return level != LogLevel::kOff && static_cast<int>(level) >= g_level.load();
}

void setLogSink(LogSink sink) {
  std::lock_guard lock(g_sink_mutex);
  g_sink = std::move(sink);
}

void logMessage(LogLevel level, std::string_view component, std::string_view message) {
  if (!isLogEnabled(level)) return;
  std::lock_guard lock(g_sink_mutex);
  if (g_sink) {
    g_sink(level, component, message);
  } else {
    defaultSink(level, component, message);
  }
}

}  // namespace navasync
