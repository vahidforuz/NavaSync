#include <gtest/gtest.h>

#include <cmath>
#include <limits>

#include "navasync/io/json_writer.hpp"

using navasync::JsonWriter;

TEST(JsonWriter, CompactNestedDocument) {
  JsonWriter w(0);
  w.beginObject();
  w.field("name", "staff").field("count", 5).field("ok", true);
  w.key("list").beginArray().value(1).value(2.5).null().endArray();
  w.key("empty_obj").beginObject().endObject();
  w.key("empty_arr").beginArray().endArray();
  w.endObject();
  EXPECT_EQ(w.str(), R"({"name":"staff","count":5,"ok":true,"list":[1,2.5,null],"empty_obj":{},"empty_arr":[]})");
}

TEST(JsonWriter, IndentedOutput) {
  JsonWriter w(2);
  w.beginObject().field("a", 1).key("b").beginArray().value(2).endArray().endObject();
  EXPECT_EQ(w.str(), "{\n  \"a\": 1,\n  \"b\": [\n    2\n  ]\n}");
}

TEST(JsonWriter, EscapesStrings) {
  EXPECT_EQ(JsonWriter::escape("a\"b\\c\n\t\x01"), "a\\\"b\\\\c\\n\\t\\u0001");
  EXPECT_EQ(JsonWriter::escape("Größe ♪"), "Größe ♪") << "UTF-8 passes through";
}

TEST(JsonWriter, NumbersAreTrimmedAndNonFiniteBecomesNull) {
  JsonWriter w(0);
  w.beginArray();
  w.value(1.5000).value(2.0).value(-0.00001).value(0.123456789, 9);
  w.value(std::numeric_limits<double>::quiet_NaN()).value(std::numeric_limits<double>::infinity());
  w.value(static_cast<std::uint64_t>(18446744073709551615ull)).value(static_cast<std::int64_t>(-42));
  w.endArray();
  EXPECT_EQ(w.str(), "[1.5,2,0,0.123456789,null,null,18446744073709551615,-42]");
}
