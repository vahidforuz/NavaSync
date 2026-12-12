#pragma once

// Minimal JSON reader (RFC 8259) for the documents the engine receives:
// correction requests from the GUI and saved correction sets. Numbers are
// doubles; object member order is kept.

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "navasync/common/result.hpp"

namespace navasync {

class JsonValue {
 public:
  using Array = std::vector<JsonValue>;
  using Object = std::vector<std::pair<std::string, JsonValue>>;

  JsonValue() = default;  // null
  static JsonValue boolean(bool b);
  static JsonValue number(double d);
  static JsonValue string(std::string s);
  static JsonValue array(Array a);
  static JsonValue object(Object o);

  [[nodiscard]] bool isNull() const { return std::holds_alternative<std::monostate>(v_); }
  [[nodiscard]] bool isBool() const { return std::holds_alternative<bool>(v_); }
  [[nodiscard]] bool isNumber() const { return std::holds_alternative<double>(v_); }
  [[nodiscard]] bool isString() const { return std::holds_alternative<std::string>(v_); }
  [[nodiscard]] bool isArray() const { return std::holds_alternative<std::shared_ptr<Array>>(v_); }
  [[nodiscard]] bool isObject() const { return std::holds_alternative<std::shared_ptr<Object>>(v_); }

  /// Typed access with a fallback when the value has another type.
  [[nodiscard]] bool asBool(bool fallback = false) const;
  [[nodiscard]] double asNumber(double fallback = 0.0) const;
  [[nodiscard]] int asInt(int fallback = 0) const;
  [[nodiscard]] std::string asString(std::string fallback = {}) const;
  [[nodiscard]] const Array& items() const;     // empty unless an array
  [[nodiscard]] const Object& members() const;  // empty unless an object

  /// Member of an object, nullptr when absent (or not an object).
  [[nodiscard]] const JsonValue* find(std::string_view key) const;
  /// Member or a shared null value.
  [[nodiscard]] const JsonValue& operator[](std::string_view key) const;
  [[nodiscard]] bool has(std::string_view key) const { return find(key) != nullptr; }

 private:
  std::variant<std::monostate, bool, double, std::string, std::shared_ptr<Array>, std::shared_ptr<Object>> v_;
};

/// Parses a complete JSON text (nesting depth limited to 128).
Result<JsonValue> parseJson(std::string_view text);

}  // namespace navasync
