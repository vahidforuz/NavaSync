#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <vector>

#include "navasync/common/logging.hpp"
#include "navasync/common/result.hpp"

using namespace navasync;

TEST(Result, HoldsValue) {
  Result<int> r = 42;
  ASSERT_TRUE(r.ok());
  EXPECT_EQ(*r, 42);
  EXPECT_TRUE(static_cast<bool>(r));
}

TEST(Result, HoldsErrorAndThrowsOnValueAccess) {
  Result<int> r = makeError(ErrorCode::kFileNotFound, "missing.pdf");
  ASSERT_FALSE(r.ok());
  EXPECT_EQ(r.error().code, ErrorCode::kFileNotFound);
  EXPECT_EQ(r.error().describe(), "file_not_found: missing.pdf");
  EXPECT_THROW((void)r.value(), BadResultAccess);
}

TEST(Result, SupportsMoveOnlyTypes) {
  Result<std::unique_ptr<int>> r = std::make_unique<int>(7);
  ASSERT_TRUE(r.ok());
  std::unique_ptr<int> p = std::move(r).value();
  EXPECT_EQ(*p, 7);
}

TEST(Result, VoidStatus) {
  Status ok = okStatus();
  EXPECT_TRUE(ok.ok());
  Status bad = makeError(ErrorCode::kInvalidArgument, "x");
  EXPECT_FALSE(bad.ok());
  EXPECT_EQ(bad.error().code, ErrorCode::kInvalidArgument);
}

TEST(ErrorCode, NamesAreStable) {
  EXPECT_EQ(toString(ErrorCode::kCorruptedData), "corrupted_data");
  EXPECT_EQ(static_cast<int>(ErrorCode::kPasswordProtected), 6);
}

TEST(Logging, CustomSinkReceivesMessagesAtOrAboveLevel) {
  std::vector<std::string> seen;
  setLogSink([&](LogLevel level, std::string_view comp, std::string_view msg) {
    seen.push_back(std::string(toString(level)) + "|" + std::string(comp) + "|" + std::string(msg));
  });
  const LogLevel previous = logLevel();
  setLogLevel(LogLevel::kInfo);
  NAVASYNC_LOG(kDebug, "test", "hidden");
  NAVASYNC_LOG(kInfo, "test", "value=" << 3);
  NAVASYNC_LOG(kError, "test", "boom");
  setLogLevel(previous);
  setLogSink({});
  ASSERT_EQ(seen.size(), 2u);
  EXPECT_EQ(seen[0], "info|test|value=3");
  EXPECT_EQ(seen[1], "error|test|boom");
}

TEST(Logging, OffDisablesEverything) {
  int calls = 0;
  setLogSink([&](LogLevel, std::string_view, std::string_view) { ++calls; });
  const LogLevel previous = logLevel();
  setLogLevel(LogLevel::kOff);
  NAVASYNC_LOG(kError, "test", "x");
  setLogLevel(previous);
  setLogSink({});
  EXPECT_EQ(calls, 0);
}
