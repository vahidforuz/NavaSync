#pragma once

// Access to the thread-local message of ns_last_error() for C ABI
// translation units other than navasync_c.cpp.

#include <string>

namespace navasync::capi {
void setLastError(const std::string& message) noexcept;
}  // namespace navasync::capi
