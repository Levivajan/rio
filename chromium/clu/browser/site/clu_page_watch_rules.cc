// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/site/clu_page_watch_rules.h"

#include <algorithm>
#include <set>
#include <utility>

#include "base/hash/hash.h"
#include "base/i18n/string_search.h"
#include "base/json/values_util.h"
#include "base/no_destructor.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "third_party/re2/src/re2/re2.h"
#include "url/gurl.h"

namespace clu {
namespace {

// "OK", "3" and such scraps say nothing about a page.
constexpr size_t kMinLine = 3;
constexpr size_t kMaxLine = 300;

int LineHash(const std::string& line) {
  return static_cast<int>(base::PersistentHash(line));
}

// Every word of `look_for` is in `line`.
bool HasWords(const std::string& line, const std::string& look_for) {
  const std::u16string text = base::UTF8ToUTF16(line);
  return std::ranges::all_of(
      base::SplitString(base::UTF8ToUTF16(look_for), base::kWhitespaceUTF16,
                        base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY),
      [&text](const std::u16string& word) {
        return base::i18n::StringSearchIgnoringCaseAndAccents(word, text,
                                                              nullptr, nullptr);
      });
}

}  // namespace

PageWatch::PageWatch() = default;
PageWatch::PageWatch(const PageWatch&) = default;
PageWatch::PageWatch(PageWatch&&) = default;
PageWatch& PageWatch::operator=(const PageWatch&) = default;
PageWatch& PageWatch::operator=(PageWatch&&) = default;
PageWatch::~PageWatch() = default;

std::vector<PageWatch> PageWatchesFrom(const base::ListValue& value) {
  std::vector<PageWatch> watches;
  for (const base::Value& entry : value) {
    const base::DictValue* row = entry.GetIfDict();
    const std::string* url = row ? row->FindString("url") : nullptr;
    if (!url || !GURL(*url).SchemeIsHTTPOrHTTPS() ||
        watches.size() == kMaxPageWatches) {
      continue;
    }
    PageWatch watch;
    watch.url = *url;
    if (const std::string* title = row->FindString("title")) {
      watch.title = *title;
    }
    if (const std::string* container = row->FindString("container")) {
      watch.container = *container;
    }
    if (const std::string* look_for = row->FindString("look_for")) {
      base::TruncateUTF8ToByteSize(*look_for, kMaxWatchLookFor * 4,
                                   &watch.look_for);
    }
    // A watch from before the choice, or junk, keeps the hour.
    if (const base::TimeDelta every =
            base::Minutes(row->FindInt("every").value_or(0));
        IsPageWatchEvery(every)) {
      watch.every = every;
    }
    watch.checked =
        base::ValueToTime(row->Find("checked")).value_or(base::Time());
    if (const base::ListValue* lines = row->FindList("lines")) {
      for (const base::Value& line : *lines) {
        if (line.is_int() && watch.lines.size() < kMaxWatchLines) {
          watch.lines.push_back(line.GetInt());
        }
      }
    }
    watches.push_back(std::move(watch));
  }
  return watches;
}

base::ListValue PageWatchesValue(const std::vector<PageWatch>& watches) {
  base::ListValue value;
  for (const PageWatch& watch : watches) {
    base::ListValue lines;
    for (int line : watch.lines) {
      lines.Append(line);
    }
    value.Append(base::DictValue()
                     .Set("url", watch.url)
                     .Set("title", watch.title)
                     .Set("container", watch.container)
                     .Set("look_for", watch.look_for)
                     .Set("every", watch.every.InMinutes())
                     .Set("checked", base::TimeToValue(watch.checked))
                     .Set("lines", std::move(lines)));
  }
  return value;
}

bool IsPageWatchEvery(base::TimeDelta every) {
  static constexpr base::TimeDelta kOffered[] = {
      base::Minutes(15), base::Hours(1), base::Hours(6), base::Days(1)};
  return std::ranges::contains(kOffered, every);
}

PageWatch* FindWatch(std::vector<PageWatch>& watches,
                     std::string_view url,
                     std::string_view container) {
  for (PageWatch& watch : watches) {
    if (watch.url == url && watch.container == container) {
      return &watch;
    }
  }
  return nullptr;
}

std::vector<std::string> WatchLines(std::string_view text) {
  static const base::NoDestructor<re2::RE2> kClock(
      R"((?i)\b\d{1,2}:\d{2}(:\d{2})?(\s?[ap]\.?m\b\.?)?)");
  static const base::NoDestructor<re2::RE2> kAgo(
      R"((?i)\b(just now|(\d+|an?|a few)\s?)"
      R"((s|secs?|seconds?|m|mins?|minutes?|h|hrs?|hours?|d|days?|weeks?|months?|years?)\s+ago)\b)");
  std::vector<std::string> lines;
  std::set<std::string> seen;
  for (std::string_view raw : base::SplitStringPiece(
           text, "\n", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY)) {
    std::string line(raw.substr(0, kMaxLine * 4));
    re2::RE2::GlobalReplace(&line, *kClock, "");
    re2::RE2::GlobalReplace(&line, *kAgo, "");
    line = base::CollapseWhitespaceASCII(line, /*trim_sequences_with_line_breaks=*/true);
    std::string cut;
    base::TruncateUTF8ToByteSize(line, kMaxLine, &cut);
    if (cut.size() < kMinLine || !seen.insert(cut).second) {
      continue;
    }
    lines.push_back(std::move(cut));
    if (lines.size() == kMaxWatchLines) {
      break;
    }
  }
  return lines;
}

std::optional<std::string> TakeNewLine(PageWatch& watch,
                                       const std::vector<std::string>& lines) {
  if (lines.empty()) {
    return std::nullopt;
  }
  const std::set<int> known(watch.lines.begin(), watch.lines.end());
  std::optional<std::string> found;
  std::vector<int> now;
  std::set<int> added;
  for (const std::string& line : lines) {
    const int hash = LineHash(line);
    if (!found && !known.empty() && !known.contains(hash) &&
        HasWords(line, watch.look_for)) {
      found = line;
    }
    if (added.insert(hash).second) {
      now.push_back(hash);
    }
  }
  for (int hash : watch.lines) {
    if (now.size() >= kMaxWatchLines) {
      break;
    }
    if (added.insert(hash).second) {
      now.push_back(hash);
    }
  }
  watch.lines = std::move(now);
  return found;
}

std::optional<size_t> NextDueWatch(const std::vector<PageWatch>& watches,
                                   base::Time now) {
  std::optional<size_t> due;
  base::TimeDelta longest;
  for (size_t i = 0; i < watches.size(); ++i) {
    const base::Time checked = watches[i].checked;
    // A look in the future is a clock that moved back: look again.
    const base::TimeDelta late = checked.is_null() || checked > now
                                     ? base::TimeDelta::Max()
                                     : now - checked - watches[i].every;
    if (late.is_negative()) {
      continue;
    }
    if (!due || late > longest) {
      due = i;
      longest = late;
    }
  }
  return due;
}

}  // namespace clu
