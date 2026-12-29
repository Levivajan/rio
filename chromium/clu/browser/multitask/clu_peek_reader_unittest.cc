// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/multitask/clu_peek_reader.h"

#include <string>

#include "base/values.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace clu {
namespace {

base::ListValue Block(const std::string& kind, const std::string& text) {
  return base::ListValue().Append(kind).Append(text);
}

std::string Words(int n) {
  std::string out;
  for (int i = 0; i < n; ++i) {
    out += "word ";
  }
  return out;
}

TEST(CluPeekReaderTest, ReadsTitleBlocksAndReadingTime) {
  base::Value value(base::DictValue()
                        .Set("title", "  The case for slow software ")
                        .Set("byline", "A. Writer")
                        .Set("blocks", base::ListValue()
                                           .Append(Block("h", "The case for slow software"))
                                           .Append(Block("p", "Most tools  get\nfaster. " + Words(460)))
                                           .Append(Block("quote", "They wait for you."))));
  std::optional<PeekReader> reader = ParsePeekReader(value, "fallback");
  ASSERT_TRUE(reader);
  EXPECT_EQ(reader->title, "The case for slow software");
  EXPECT_EQ(reader->byline, "A. Writer");
  // The heading that repeats the title is dropped; whitespace runs fold.
  ASSERT_EQ(reader->blocks.size(), 2u);
  EXPECT_EQ(reader->blocks[0].kind, "p");
  EXPECT_EQ(reader->blocks[0].text.rfind("Most tools get faster. word", 0), 0u);
  EXPECT_EQ(reader->blocks[1].kind, "quote");
  EXPECT_EQ(reader->minutes, 3);
  const base::DictValue dict = PeekReaderToValue(*reader);
  EXPECT_EQ(dict.FindList("blocks")->size(), 2u);
  EXPECT_EQ(*dict.FindInt("minutes"), 3);
}

TEST(CluPeekReaderTest, DropsJunkAndRefusesShortPages) {
  // Not a dict, no blocks, too little text.
  EXPECT_FALSE(ParsePeekReader(base::Value(), "t"));
  EXPECT_FALSE(ParsePeekReader(base::Value("text"), "t"));
  EXPECT_FALSE(ParsePeekReader(base::Value(base::DictValue().Set("title", "x")), "t"));
  EXPECT_FALSE(ParsePeekReader(
      base::Value(base::DictValue().Set("blocks", base::ListValue().Append(Block("p", "Short.")))), "t"));

  base::Value junk(base::DictValue().Set(
      "blocks", base::ListValue()
                    .Append(Block("script", Words(100)))
                    .Append(base::ListValue().Append(1).Append(2))
                    .Append("loose")
                    .Append(Block("p", "   "))
                    .Append(Block("li", Words(60)))));
  std::optional<PeekReader> reader = ParsePeekReader(junk, "Page title");
  ASSERT_TRUE(reader);
  EXPECT_EQ(reader->title, "Page title");
  ASSERT_EQ(reader->blocks.size(), 1u);
  EXPECT_EQ(reader->blocks[0].kind, "li");
  EXPECT_EQ(reader->minutes, 1);
}

TEST(CluPeekReaderTest, CapsBlocksAndBytes) {
  base::ListValue blocks;
  for (int i = 0; i < 1000; ++i) {
    blocks.Append(Block("p", std::string(10000, 'a')));
  }
  std::optional<PeekReader> reader =
      ParsePeekReader(base::Value(base::DictValue().Set("blocks", std::move(blocks))), "t");
  ASSERT_TRUE(reader);
  size_t total = 0;
  for (const PeekReaderBlock& block : reader->blocks) {
    EXPECT_LE(block.text.size(), kReaderMaxBlockBytes);
    total += block.text.size();
  }
  EXPECT_LE(total, kReaderMaxTotalBytes);
  EXPECT_LE(reader->blocks.size(), kReaderMaxBlocks);
}

}  // namespace
}  // namespace clu
