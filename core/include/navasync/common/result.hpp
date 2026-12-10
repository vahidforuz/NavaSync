#pragma once

#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>

namespace navasync {

/// Error categories shared by every NavaSync module.
///
/// The numeric values are part of the future C ABI (they will be returned to
/// Dart through FFI), so existing values must never be renumbered.
enum class ErrorCode : int {
  kOk = 0,
  kInvalidArgument = 1,
  kFileNotFound = 2,
  kIoError = 3,
  kUnsupportedFormat = 4,
  kCorruptedData = 5,
  kPasswordProtected = 6,
  kOutOfRange = 7,
  kResourceExhausted = 8,
  kProcessingFailed = 9,
  kInternal = 10,
};

/// Stable, human readable name of an error code ("file_not_found", ...).
std::string_view toString(ErrorCode code) noexcept;

/// An error value: a category plus a human readable message.
struct Error {
  ErrorCode code = ErrorCode::kInternal;
  std::string message;

  /// "<code>: <message>"
  [[nodiscard]] std::string describe() const;
};

inline Error makeError(ErrorCode code, std::string message) {
  return Error{code, std::move(message)};
}

/// Thrown only when a caller accesses the value of a failed Result (a
/// programming error). NavaSync APIs never throw for expected failures.
class BadResultAccess : public std::logic_error {
 public:
  explicit BadResultAccess(const Error& error)
      : std::logic_error("bad Result access: " + error.describe()) {}
};

/// Minimal `expected`-like type (std::expected is C++23).
///
/// All fallible NavaSync operations return a Result instead of throwing so
/// that errors can cross the future C ABI boundary safely.
template <typename T>
class [[nodiscard]] Result {
  static_assert(!std::is_same_v<std::remove_cv_t<T>, Error>, "Result<Error> is ambiguous");

 public:
  Result(const T& value) : storage_(value) {}             // NOLINT(google-explicit-constructor)
  Result(T&& value) : storage_(std::move(value)) {}       // NOLINT(google-explicit-constructor)
  Result(Error error) : storage_(std::move(error)) {}     // NOLINT(google-explicit-constructor)

  [[nodiscard]] bool ok() const noexcept { return storage_.index() == 0; }
  explicit operator bool() const noexcept { return ok(); }

  T& value() & {
    ensureOk();
    return std::get<0>(storage_);
  }
  const T& value() const& {
    ensureOk();
    return std::get<0>(storage_);
  }
  T&& value() && {
    ensureOk();
    return std::get<0>(std::move(storage_));
  }

  T& operator*() & { return value(); }
  const T& operator*() const& { return value(); }
  T&& operator*() && { return std::move(*this).value(); }
  T* operator->() { return &value(); }
  const T* operator->() const { return &value(); }

  /// Precondition: !ok().
  [[nodiscard]] const Error& error() const& { return std::get<1>(storage_); }

 private:
  void ensureOk() const {
    if (!ok()) throw BadResultAccess(std::get<1>(storage_));
  }
  std::variant<T, Error> storage_;
};

/// Result specialisation for operations without a value.
template <>
class [[nodiscard]] Result<void> {
 public:
  Result() = default;
  Result(Error error) : error_(std::move(error)), ok_(false) {}  // NOLINT(google-explicit-constructor)

  [[nodiscard]] bool ok() const noexcept { return ok_; }
  explicit operator bool() const noexcept { return ok_; }
  [[nodiscard]] const Error& error() const& { return error_; }

 private:
  Error error_{};
  bool ok_ = true;
};

using Status = Result<void>;

inline Status okStatus() { return {}; }

}  // namespace navasync
