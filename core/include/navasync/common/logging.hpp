#pragma once

#include <functional>
#include <sstream>
#include <string_view>

namespace navasync {

enum class LogLevel : int { kTrace = 0, kDebug = 1, kInfo = 2, kWarning = 3, kError = 4, kOff = 5 };

std::string_view toString(LogLevel level) noexcept;

/// A log sink receives every message at or above the active level. Sinks are
/// how the host application (CLI, Flutter through FFI, ...) captures logs.
using LogSink = std::function<void(LogLevel level, std::string_view component, std::string_view message)>;

/// Global minimum level (default: kWarning). Thread-safe.
void setLogLevel(LogLevel level) noexcept;
[[nodiscard]] LogLevel logLevel() noexcept;
[[nodiscard]] bool isLogEnabled(LogLevel level) noexcept;

/// Replace the sink (default writes to stderr). Passing an empty function
/// restores the default sink. Thread-safe.
void setLogSink(LogSink sink);

/// Emit one message. Thread-safe.
void logMessage(LogLevel level, std::string_view component, std::string_view message);

}  // namespace navasync

/// Streaming log macro: NAVASYNC_LOG(kInfo, "import", "pages=" << n);
/// The message expression is evaluated only when the level is enabled.
#define NAVASYNC_LOG(level, component, stream_expr)                                   \
  do {                                                                                \
    if (::navasync::isLogEnabled(::navasync::LogLevel::level)) {                      \
      std::ostringstream navasync_log_stream_;                                        \
      navasync_log_stream_ << stream_expr;                                            \
      ::navasync::logMessage(::navasync::LogLevel::level, component,                  \
                             navasync_log_stream_.str());                             \
    }                                                                                 \
  } while (false)
