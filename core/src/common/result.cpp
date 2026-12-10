#include "navasync/common/result.hpp"

namespace navasync {

std::string_view toString(ErrorCode code) noexcept {
  switch (code) {
    case ErrorCode::kOk: return "ok";
    case ErrorCode::kInvalidArgument: return "invalid_argument";
    case ErrorCode::kFileNotFound: return "file_not_found";
    case ErrorCode::kIoError: return "io_error";
    case ErrorCode::kUnsupportedFormat: return "unsupported_format";
    case ErrorCode::kCorruptedData: return "corrupted_data";
    case ErrorCode::kPasswordProtected: return "password_protected";
    case ErrorCode::kOutOfRange: return "out_of_range";
    case ErrorCode::kResourceExhausted: return "resource_exhausted";
    case ErrorCode::kProcessingFailed: return "processing_failed";
    case ErrorCode::kInternal: return "internal";
  }
  return "unknown";
}

std::string Error::describe() const {
  std::string out(toString(code));
  out += ": ";
  out += message;
  return out;
}

}  // namespace navasync
