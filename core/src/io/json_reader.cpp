#include "navasync/io/json_reader.hpp"

#include <cmath>
#include <cstdlib>

namespace navasync {

JsonValue JsonValue::boolean(bool b) {
  JsonValue v;
  v.v_ = b;
  return v;
}
JsonValue JsonValue::number(double d) {
  JsonValue v;
  v.v_ = d;
  return v;
}
JsonValue JsonValue::string(std::string s) {
  JsonValue v;
  v.v_ = std::move(s);
  return v;
}
JsonValue JsonValue::array(Array a) {
  JsonValue v;
  v.v_ = std::make_shared<Array>(std::move(a));
  return v;
}
JsonValue JsonValue::object(Object o) {
  JsonValue v;
  v.v_ = std::make_shared<Object>(std::move(o));
  return v;
}

bool JsonValue::asBool(bool fallback) const { return isBool() ? std::get<bool>(v_) : fallback; }
double JsonValue::asNumber(double fallback) const { return isNumber() ? std::get<double>(v_) : fallback; }
int JsonValue::asInt(int fallback) const {
  if (!isNumber()) return fallback;
  const double d = std::get<double>(v_);
  return std::isfinite(d) && std::abs(d) < 2e9 ? static_cast<int>(std::lround(d)) : fallback;
}
std::string JsonValue::asString(std::string fallback) const {
  return isString() ? std::get<std::string>(v_) : std::move(fallback);
}
const JsonValue::Array& JsonValue::items() const {
  static const Array empty;
  return isArray() ? *std::get<std::shared_ptr<Array>>(v_) : empty;
}
const JsonValue::Object& JsonValue::members() const {
  static const Object empty;
  return isObject() ? *std::get<std::shared_ptr<Object>>(v_) : empty;
}
const JsonValue* JsonValue::find(std::string_view key) const {
  for (const auto& [k, v] : members()) {
    if (k == key) return &v;
  }
  return nullptr;
}
const JsonValue& JsonValue::operator[](std::string_view key) const {
  static const JsonValue null;
  const JsonValue* v = find(key);
  return v ? *v : null;
}

namespace {

class Parser {
 public:
  explicit Parser(std::string_view t) : t_(t) {}

  Result<JsonValue> document() {
    auto v = value(0);
    if (!v) return v;
    skip();
    if (i_ != t_.size()) return fail("unexpected text after the JSON value");
    return v;
  }

 private:
  Error fail(const std::string& what) const {
    return makeError(ErrorCode::kInvalidArgument, "invalid JSON at offset " + std::to_string(i_) + ": " + what);
  }
  void skip() {
    while (i_ < t_.size() && (t_[i_] == ' ' || t_[i_] == '\t' || t_[i_] == '\n' || t_[i_] == '\r')) ++i_;
  }
  bool literal(std::string_view word) {
    if (t_.substr(i_, word.size()) != word) return false;
    i_ += word.size();
    return true;
  }

  Result<JsonValue> value(int depth) {
    if (depth > 128) return fail("nesting too deep");
    skip();
    if (i_ >= t_.size()) return fail("unexpected end");
    const char c = t_[i_];
    if (c == '{') return object(depth);
    if (c == '[') return array(depth);
    if (c == '"') {
      auto s = string();
      if (!s) return s.error();
      return JsonValue::string(std::move(s).value());
    }
    if (literal("true")) return JsonValue::boolean(true);
    if (literal("false")) return JsonValue::boolean(false);
    if (literal("null")) return JsonValue();
    return number();
  }

  Result<JsonValue> number() {
    const std::size_t start = i_;
    if (i_ < t_.size() && t_[i_] == '-') ++i_;
    bool digits = false;
    while (i_ < t_.size() && ((t_[i_] >= '0' && t_[i_] <= '9') || t_[i_] == '.' || t_[i_] == 'e' || t_[i_] == 'E' ||
                              t_[i_] == '+' || t_[i_] == '-')) {
      digits = true;
      ++i_;
    }
    if (!digits) return fail("expected a value");
    const std::string text(t_.substr(start, i_ - start));
    char* end = nullptr;
    const double d = std::strtod(text.c_str(), &end);
    if (end != text.c_str() + text.size() || !std::isfinite(d)) return fail("malformed number");
    return JsonValue::number(d);
  }

  static void utf8(std::string& out, unsigned cp) {
    if (cp < 0x80) {
      out += static_cast<char>(cp);
    } else if (cp < 0x800) {
      out += static_cast<char>(0xC0 | (cp >> 6));
      out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
      out += static_cast<char>(0xE0 | (cp >> 12));
      out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
      out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
      out += static_cast<char>(0xF0 | (cp >> 18));
      out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
      out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
      out += static_cast<char>(0x80 | (cp & 0x3F));
    }
  }

  bool hex4(unsigned& cp) {
    if (i_ + 4 > t_.size()) return false;
    cp = 0;
    for (int k = 0; k < 4; ++k) {
      const char h = t_[i_++];
      cp <<= 4;
      if (h >= '0' && h <= '9') cp |= static_cast<unsigned>(h - '0');
      else if (h >= 'a' && h <= 'f') cp |= static_cast<unsigned>(h - 'a' + 10);
      else if (h >= 'A' && h <= 'F') cp |= static_cast<unsigned>(h - 'A' + 10);
      else return false;
    }
    return true;
  }

  Result<std::string> string() {
    ++i_;  // opening quote
    std::string out;
    while (i_ < t_.size()) {
      const char c = t_[i_++];
      if (c == '"') return out;
      if (static_cast<unsigned char>(c) < 0x20) return fail("control character in string");
      if (c != '\\') {
        out += c;
        continue;
      }
      if (i_ >= t_.size()) break;
      const char e = t_[i_++];
      switch (e) {
        case '"': out += '"'; break;
        case '\\': out += '\\'; break;
        case '/': out += '/'; break;
        case 'b': out += '\b'; break;
        case 'f': out += '\f'; break;
        case 'n': out += '\n'; break;
        case 'r': out += '\r'; break;
        case 't': out += '\t'; break;
        case 'u': {
          unsigned cp = 0;
          if (!hex4(cp)) return fail("malformed \\u escape");
          if (cp >= 0xD800 && cp <= 0xDBFF && t_.substr(i_, 2) == "\\u") {
            i_ += 2;
            unsigned low = 0;
            if (!hex4(low) || low < 0xDC00 || low > 0xDFFF) return fail("malformed surrogate pair");
            cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
          }
          utf8(out, cp);
          break;
        }
        default: return fail("unknown escape");
      }
    }
    return fail("unterminated string");
  }

  Result<JsonValue> array(int depth) {
    ++i_;
    JsonValue::Array items;
    skip();
    if (i_ < t_.size() && t_[i_] == ']') {
      ++i_;
      return JsonValue::array(std::move(items));
    }
    while (true) {
      auto v = value(depth + 1);
      if (!v) return v;
      items.push_back(std::move(v).value());
      skip();
      if (i_ < t_.size() && t_[i_] == ',') {
        ++i_;
        continue;
      }
      if (i_ < t_.size() && t_[i_] == ']') {
        ++i_;
        return JsonValue::array(std::move(items));
      }
      return fail("expected ',' or ']'");
    }
  }

  Result<JsonValue> object(int depth) {
    ++i_;
    JsonValue::Object members;
    skip();
    if (i_ < t_.size() && t_[i_] == '}') {
      ++i_;
      return JsonValue::object(std::move(members));
    }
    while (true) {
      skip();
      if (i_ >= t_.size() || t_[i_] != '"') return fail("expected a member name");
      auto k = string();
      if (!k) return k.error();
      skip();
      if (i_ >= t_.size() || t_[i_] != ':') return fail("expected ':'");
      ++i_;
      auto v = value(depth + 1);
      if (!v) return v;
      members.emplace_back(std::move(k).value(), std::move(v).value());
      skip();
      if (i_ < t_.size() && t_[i_] == ',') {
        ++i_;
        continue;
      }
      if (i_ < t_.size() && t_[i_] == '}') {
        ++i_;
        return JsonValue::object(std::move(members));
      }
      return fail("expected ',' or '}'");
    }
  }

  std::string_view t_;
  std::size_t i_ = 0;
};

}  // namespace

Result<JsonValue> parseJson(std::string_view text) { return Parser(text).document(); }

}  // namespace navasync
