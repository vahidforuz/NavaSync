enum LogLevel { trace, debug, info, warning, error }

LogLevel parseLogLevel(String s) => switch (s) {
      'trace' => LogLevel.trace,
      'debug' => LogLevel.debug,
      'warning' => LogLevel.warning,
      'error' => LogLevel.error,
      _ => LogLevel.info,
    };

class LogEntry {
  LogEntry(this.level, this.source, this.message, [DateTime? time]) : time = time ?? DateTime.now();
  final LogLevel level;
  final String source; // "app" or an engine component
  final String message;
  final DateTime time;

  @override
  String toString() {
    String two(int v) => v.toString().padLeft(2, '0');
    final t = '${two(time.hour)}:${two(time.minute)}:${two(time.second)}';
    return '$t ${level.name.toUpperCase().padRight(7)} [$source] $message';
  }
}
