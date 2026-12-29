// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/multitask/clu_peek_reader.h"

#include <algorithm>
#include <string_view>

#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/whitespace_constants.h"

namespace clu {

namespace {

constexpr std::string_view kKinds[] = {"h", "p", "quote", "li", "pre"};
// Words a minute for the reading time.
constexpr size_t kWordsPerMinute = 230;

// Trimmed, whitespace runs folded to one space (pre keeps its lines), cut to `max_bytes` on a UTF-8 boundary.
std::string Clean(std::string_view text, size_t max_bytes, bool keep_lines) {
  std::string out;
  if (keep_lines) {
    out = std::string(base::TrimWhitespaceASCII(text, base::TRIM_ALL));
  } else {
    out = base::CollapseWhitespaceASCII(text, /*trim_sequences_with_line_breaks=*/false);
  }
  if (!base::IsStringUTF8(out)) {
    return std::string();
  }
  base::TruncateUTF8ToByteSize(out, max_bytes, &out);
  return out;
}

}  // namespace

PeekReader::PeekReader() = default;
PeekReader::PeekReader(const PeekReader&) = default;
PeekReader& PeekReader::operator=(const PeekReader&) = default;
PeekReader::~PeekReader() = default;

const char16_t* PeekReaderScript() {
  // The article, else the main landmark, else the body. Navigation, headers, footers, asides, forms and hidden parts
  // are skipped, and a block inside another block is read once with its parent.
  return u"(() => {"
         u"const root = document.querySelector('article') || document.querySelector('main, [role=main]') || document.body;"
         u"if (!root) return null;"
         u"const blocks = []; let total = 0;"
         u"for (const el of root.querySelectorAll('h1,h2,h3,h4,p,blockquote,li,pre')) {"
         u"if (el.closest('nav,footer,aside,form,[aria-hidden=true],[hidden]')) continue;"
         u"if (el.parentElement && el.parentElement.closest('p,blockquote,li,pre')) continue;"
         u"const tag = el.tagName;"
         u"const kind = tag[0] === 'H' ? 'h' : tag === 'BLOCKQUOTE' ? 'quote' : tag === 'LI' ? 'li' : tag === 'PRE' ? 'pre' : 'p';"
         u"const text = kind === 'pre' ? (el.innerText || '') : (el.innerText || '').replace(/\\s+/g, ' ').trim();"
         u"if (!text.trim()) continue;"
         u"blocks.push([kind, text.slice(0, 4000)]); total += text.length;"
         u"if (blocks.length >= 400 || total > 120000) break;"
         u"}"
         u"const h1 = root.querySelector('h1');"
         u"const author = document.querySelector('meta[name=author]');"
         u"return { title: ((h1 && h1.innerText) || document.title || '').trim().slice(0, 300),"
         u"byline: String((author && author.content) || '').trim().slice(0, 200), blocks };"
         u"})()";
}

std::optional<PeekReader> ParsePeekReader(const base::Value& value,
                                          const std::string& fallback_title) {
  const base::DictValue* dict = value.GetIfDict();
  if (!dict) {
    return std::nullopt;
  }
  const base::ListValue* list = dict->FindList("blocks");
  if (!list) {
    return std::nullopt;
  }
  PeekReader reader;
  const std::string* title = dict->FindString("title");
  reader.title = Clean(title ? *title : std::string_view(), kReaderMaxTitleBytes, false);
  if (reader.title.empty()) {
    reader.title = Clean(fallback_title, kReaderMaxTitleBytes, false);
  }
  const std::string* byline = dict->FindString("byline");
  reader.byline = Clean(byline ? *byline : std::string_view(), 200, false);

  size_t total = 0;
  size_t words = 0;
  for (const base::Value& item : *list) {
    if (reader.blocks.size() >= kReaderMaxBlocks || total >= kReaderMaxTotalBytes) {
      break;
    }
    const base::ListValue* pair = item.GetIfList();
    if (!pair || pair->size() != 2 || !(*pair)[0].is_string() ||
        !(*pair)[1].is_string()) {
      continue;
    }
    const std::string& kind = (*pair)[0].GetString();
    if (std::find(std::begin(kKinds), std::end(kKinds), kind) == std::end(kKinds)) {
      continue;
    }
    std::string text = Clean((*pair)[1].GetString(),
                             std::min(kReaderMaxBlockBytes, kReaderMaxTotalBytes - total),
                             kind == "pre");
    if (text.empty()) {
      continue;
    }
    // The title shows above the column; its own heading would repeat it.
    if (kind == "h" && reader.blocks.empty() && text == reader.title) {
      continue;
    }
    total += text.size();
    words += base::SplitStringPiece(text, base::kWhitespaceASCII,
                                    base::TRIM_WHITESPACE,
                                    base::SPLIT_WANT_NONEMPTY)
                 .size();
    reader.blocks.push_back({kind, std::move(text)});
  }
  if (total < kReaderMinTextBytes) {
    return std::nullopt;
  }
  reader.minutes = static_cast<int>(
      std::max<size_t>(1, (words + kWordsPerMinute - 1) / kWordsPerMinute));
  return reader;
}

base::DictValue PeekReaderToValue(const PeekReader& reader) {
  base::ListValue blocks;
  for (const PeekReaderBlock& block : reader.blocks) {
    blocks.Append(base::DictValue().Set("kind", block.kind).Set("text", block.text));
  }
  return base::DictValue()
      .Set("title", reader.title)
      .Set("byline", reader.byline)
      .Set("minutes", reader.minutes)
      .Set("blocks", std::move(blocks));
}

}  // namespace clu
