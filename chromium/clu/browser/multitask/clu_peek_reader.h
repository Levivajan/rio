// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_MULTITASK_CLU_PEEK_READER_H_
#define CLU_BROWSER_MULTITASK_CLU_PEEK_READER_H_

#include <optional>
#include <string>
#include <vector>

#include "base/values.h"

// Reader in Peek (beta.peekReader): the script that reads a page's article in an isolated
// world, and the check of what it returns. Pure, so clu_unittests covers it.
namespace clu {

// The beta switch (registered by the settings tab as kBetaPeekReaderKey, default false).
inline constexpr char kPeekReaderSwitch[] = "beta.peekReader";

// Caps on what the page hands back: the page is untrusted, so the browser enforces them again.
inline constexpr size_t kReaderMaxBlocks = 400;
inline constexpr size_t kReaderMaxBlockBytes = 4000;
inline constexpr size_t kReaderMaxTotalBytes = 120000;
inline constexpr size_t kReaderMaxTitleBytes = 300;
// Less text than this is no article: Reader says so and the page stays.
inline constexpr size_t kReaderMinTextBytes = 200;

struct PeekReaderBlock {
  // "h", "p", "quote", "li" or "pre" (PeekReaderBlock in src/shared/state/multitask.ts).
  std::string kind;
  std::string text;
};

struct PeekReader {
  PeekReader();
  PeekReader(const PeekReader&);
  PeekReader& operator=(const PeekReader&);
  ~PeekReader();

  std::string title;
  std::string byline;
  int minutes = 1;
  std::vector<PeekReaderBlock> blocks;
};

// The script run in the Peek page's isolated world. It returns {title, byline, blocks: [[kind, text], ...]} or null.
const char16_t* PeekReaderScript();

// What the script returned, checked: unknown kinds, non-strings and empty text are dropped, every string is trimmed and
// capped, and a result with less than kReaderMinTextBytes of text is nullopt. `fallback_title` (the page's title)
// stands in for a missing one.
std::optional<PeekReader> ParsePeekReader(const base::Value& value,
                                          const std::string& fallback_title);

// windows[id].peek.reader.
base::DictValue PeekReaderToValue(const PeekReader& reader);

}  // namespace clu

#endif  // CLU_BROWSER_MULTITASK_CLU_PEEK_READER_H_
