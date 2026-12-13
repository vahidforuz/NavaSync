#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace navasync {

/// Minimal streaming JSON writer (UTF-8 in, UTF-8 out). Produces compact or
/// indented, standards-conforming output; non-finite numbers become null.
/// Misuse (e.g. a value where a key is expected) is a programming error and
/// is not diagnosed.
class JsonWriter {
 public:
  explicit JsonWriter(int indent = 2) : indent_(indent) {}

  JsonWriter& beginObject();
  JsonWriter& endObject();
  JsonWriter& beginArray();
  JsonWriter& endArray();
  JsonWriter& key(std::string_view k);

  JsonWriter& value(std::string_view v);
  JsonWriter& value(const char* v) { return value(std::string_view(v)); }
  JsonWriter& value(const std::string& v) { return value(std::string_view(v)); }
  JsonWriter& value(bool v);
  JsonWriter& value(int v) { return value(static_cast<std::int64_t>(v)); }
  JsonWriter& value(std::int64_t v);
  JsonWriter& value(std::uint64_t v);
  JsonWriter& value(double v, int precision = 4);
  JsonWriter& null();
  /// Inserts an already serialised JSON value verbatim.
  JsonWriter& raw(std::string_view json);

  /// Shorthand for key(k).value(v).
  template <typename T>
  JsonWriter& field(std::string_view k, const T& v) {
    key(k);
    return value(v);
  }
  JsonWriter& field(std::string_view k, double v, int precision) {
    key(k);
    return value(v, precision);
  }

  [[nodiscard]] const std::string& str() const { return out_; }

  static std::string escape(std::string_view s);

 private:
  void beforeValue();
  void newline();

  std::string out_;
  int indent_;
  std::vector<bool> first_;  // per open container: no element written yet
  bool after_key_ = false;
};

}  // namespace navasync
