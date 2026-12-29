// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ai/clu_ai_skills.h"

#include <vector>

#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"

namespace clu {

namespace {

constexpr size_t kMaxQuestion = 500;
constexpr size_t kMaxAnswerText = 600;
constexpr size_t kQuoteWords = 8;

}  // namespace

bool SkillFitsModel(std::string_view text) {
  const std::string_view trimmed =
      base::TrimWhitespaceASCII(text, base::TRIM_ALL);
  return !trimmed.empty() &&
         base::UTF8ToUTF16(trimmed).size() <= kMaxModelText;
}

std::string SkillAnswerLines(std::string_view answer) {
  std::string text;
  text.reserve(answer.size());
  for (size_t i = 0; i < answer.size(); ++i) {
    if (answer[i] == '\\' && i + 1 < answer.size() &&
        (answer[i + 1] == 'n' || answer[i + 1] == '\\')) {
      text.push_back(answer[i + 1] == 'n' ? '\n' : '\\');
      ++i;
    } else {
      text.push_back(answer[i]);
    }
  }
  std::vector<std::string_view> lines = base::SplitStringPiece(
      text, "\n", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
  return base::JoinString(lines, "\n");
}

bool IsPageQuestion(std::u16string_view text) {
  const std::u16string_view trimmed = base::TrimWhitespace(text, base::TRIM_ALL);
  if (trimmed.empty() || trimmed.size() > kMaxQuestion) {
    return false;
  }
  if (trimmed.back() == u'?') {
    return true;
  }
  return base::SplitStringPiece(trimmed, base::kWhitespaceUTF16,
                                base::TRIM_WHITESPACE,
                                base::SPLIT_WANT_NONEMPTY)
             .size() >= 3;
}

std::optional<PageAnswer> ParsePageAnswer(std::string_view answer,
                                          std::string_view page_text) {
  const size_t bar = answer.find("||");
  std::string text(base::TrimWhitespaceASCII(answer.substr(0, bar),
                                             base::TRIM_ALL));
  if (text.empty() || !base::IsStringUTF8(text)) {
    return std::nullopt;
  }
  const std::string lower = base::ToLowerASCII(text);
  for (std::string_view refusal :
       {"i'm sorry", "i am sorry", "i can't", "i cannot", "sorry",
        "as an ai"}) {
    if (lower.starts_with(refusal)) {
      return std::nullopt;
    }
  }
  base::TruncateUTF8ToByteSize(text, kMaxAnswerText, &text);
  PageAnswer out{std::move(text), std::string()};
  if (bar == std::string_view::npos) {
    return out;
  }
  std::string quote(base::TrimWhitespaceASCII(answer.substr(bar + 2),
                                              base::TRIM_ALL));
  base::TrimString(quote, "\"'", &quote);
  if (quote.empty() || !base::IsStringUTF8(quote)) {
    return out;
  }
  if (page_text.find(quote) != std::string_view::npos) {
    base::TruncateUTF8ToByteSize(quote, kMaxQuestion, &quote);
    out.quote = std::move(quote);
    return out;
  }
  // The model may change the sentence's end: its first words still find it.
  std::vector<std::string_view> words = base::SplitStringPiece(
      quote, " ", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
  if (words.size() > kQuoteWords) {
    words.resize(kQuoteWords);
    const std::string start = base::JoinString(words, " ");
    if (page_text.find(start) != std::string_view::npos) {
      out.quote = start;
    }
  }
  return out;
}

}  // namespace clu
