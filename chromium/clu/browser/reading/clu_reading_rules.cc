// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/reading/clu_reading_rules.h"

#include <algorithm>

#include "base/containers/fixed_flat_map.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "url/gurl.h"

namespace clu {

namespace {

const char* StatusText(TranslationStatus status) {
  switch (status) {
    case TranslationStatus::kNone:
      return "none";
    case TranslationStatus::kOffer:
      return "offer";
    case TranslationStatus::kTranslating:
      return "translating";
    case TranslationStatus::kTranslated:
      return "translated";
  }
}

base::Value ProblemValue(TranslationProblem problem) {
  switch (problem) {
    case TranslationProblem::kNone:
      return base::Value();
    case TranslationProblem::kOldMacos:
      return base::Value("old-macos");
    case TranslationProblem::kNotInstalled:
      return base::Value("not-installed");
    case TranslationProblem::kUnsupported:
      return base::Value("unsupported");
    case TranslationProblem::kNoText:
      return base::Value("no-text");
    case TranslationProblem::kFailed:
      return base::Value("failed");
  }
}

std::vector<std::string> Languages(std::string_view csv) {
  std::vector<std::string> out;
  for (std::string_view tag : base::SplitStringPiece(
           csv, ",", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY)) {
    std::string language = MacLanguage(tag);
    if (!language.empty()) {
      out.push_back(std::move(language));
    }
  }
  return out;
}

std::optional<base::DictValue> ParseDict(std::string_view json) {
  std::optional<base::Value> value =
      base::JSONReader::Read(json, base::JSON_PARSE_RFC);
  if (!value || !value->is_dict()) {
    return std::nullopt;
  }
  return std::move(*value).TakeDict();
}

}  // namespace

TranslatorLine::TranslatorLine() = default;
TranslatorLine::TranslatorLine(TranslatorLine&&) = default;
TranslatorLine& TranslatorLine::operator=(TranslatorLine&&) = default;
TranslatorLine::~TranslatorLine() = default;

TextBatch::TextBatch() = default;
TextBatch::TextBatch(TextBatch&&) = default;
TextBatch& TextBatch::operator=(TextBatch&&) = default;
TextBatch::~TextBatch() = default;

base::DictValue ReaderValue(const ReadingSnapshot& s) {
  return base::DictValue()
      .Set("available", s.reader_available)
      .Set("on", s.reader_on);
}

base::Value TranslationValue(const ReadingSnapshot& s) {
  if (!s.translation) {
    return base::Value();
  }
  const TranslationSnapshot& t = *s.translation;
  return base::Value(
      base::DictValue()
          .Set("source", t.source.empty() ? base::Value() : base::Value(t.source))
          .Set("target", t.target)
          .Set("status", StatusText(t.status))
          .Set("problem", ProblemValue(t.problem))
          .Set("progress", std::clamp(t.percent, 0, 100) / 100.0)
          .Set("alwaysLanguage", t.always_language)
          .Set("neverLanguage", t.never_language)
          .Set("neverSite", t.never_site));
}

bool IsReadableUrl(const GURL& url) {
  return url.is_valid() && url.SchemeIsHTTPOrHTTPS();
}

bool OffersReader(const GURL& url) {
  return IsReadableUrl(url) && url.path().size() > 1;
}

std::string MacLanguage(std::string_view language) {
  std::string tag = base::ToLowerASCII(language);
  std::ranges::replace(tag, '_', '-');
  const std::string primary = tag.substr(0, tag.find('-'));
  if (primary.size() < 2 || primary.size() > 3 || tag.size() > 35 ||
      primary == "und" ||
      !std::ranges::all_of(primary, &base::IsAsciiLower<char>)) {
    return std::string();
  }
  if (primary == "zh") {
    const bool traditional = tag.find("-hant") != std::string::npos ||
                             tag == "zh-tw" || tag == "zh-hk" || tag == "zh-mo";
    return traditional ? "zh-TW" : "zh";
  }
  // The old codes Chromium still uses.
  static constexpr auto kNames =
      base::MakeFixedFlatMap<std::string_view, std::string_view>({
          {"in", "id"},
          {"iw", "he"},
          {"ji", "yi"},
          {"jw", "jv"},
          {"no", "nb"},
          {"tl", "fil"},
      });
  const auto it = kNames.find(primary);
  return it == kNames.end() ? primary : std::string(it->second);
}

std::string ChromiumLanguage(std::string_view mac_language) {
  return mac_language == "zh" ? "zh-CN" : std::string(mac_language);
}

bool SameLanguage(std::string_view a, std::string_view b) {
  const std::string left = MacLanguage(a);
  return !left.empty() && left == MacLanguage(b);
}

bool ReadsLanguage(std::string_view reads, std::string_view source) {
  return std::ranges::any_of(Languages(reads), [&](const std::string& tag) {
    return SameLanguage(tag, source);
  });
}

std::string TargetLanguage(std::string_view chosen,
                           std::string_view reads,
                           std::string_view source,
                           const std::vector<std::string>& supported) {
  if (!chosen.empty()) {
    return std::string(chosen);
  }
  for (const std::string& tag : Languages(reads)) {
    if (SameLanguage(tag, source)) {
      continue;
    }
    if (supported.empty() || std::ranges::contains(supported, tag)) {
      return tag;
    }
  }
  return "en";
}

bool ShouldOffer(const OfferInput& in) {
  if (in.source.empty() || in.target.empty() || in.no_translate ||
      in.never_language || in.never_site ||
      SameLanguage(in.source, in.target)) {
    return false;
  }
  if (in.always_language) {
    return true;
  }
  return in.offer && !ReadsLanguage(in.reads, in.source);
}

std::string TranslateRequest(std::string_view source,
                             std::string_view target,
                             const std::vector<std::string>& texts) {
  base::ListValue list;
  for (const std::string& text : texts) {
    list.Append(text);
  }
  return base::WriteJson(base::DictValue()
                             .Set("from", source)
                             .Set("to", target)
                             .Set("texts", std::move(list)))
      .value_or(std::string());
}

TranslatorLine ParseTranslatorLine(std::string_view line, int count) {
  TranslatorLine out;
  std::optional<base::DictValue> dict = ParseDict(line);
  if (!dict) {
    return out;
  }
  if (dict->FindBool("done").value_or(false)) {
    out.kind = TranslatorLine::Kind::kDone;
    return out;
  }
  if (const std::string* error = dict->FindString("error")) {
    out.kind = TranslatorLine::Kind::kError;
    out.problem = *error == "not-installed" ? TranslationProblem::kNotInstalled
                  : *error == "unsupported" ? TranslationProblem::kUnsupported
                                            : TranslationProblem::kFailed;
    return out;
  }
  const std::optional<int> index = dict->FindInt("i");
  const std::string* text = dict->FindString("t");
  if (index && text && *index >= 0 && *index < count) {
    out.kind = TranslatorLine::Kind::kText;
    out.index = *index;
    out.text = *text;
  }
  return out;
}

std::vector<std::string> TakeLines(std::string& buffer) {
  std::vector<std::string> out;
  size_t start = 0;
  for (size_t end = buffer.find('\n'); end != std::string::npos;
       end = buffer.find('\n', start)) {
    if (end > start) {
      out.push_back(buffer.substr(start, end - start));
    }
    start = end + 1;
  }
  buffer.erase(0, start);
  return out;
}

std::optional<PairStatus> ParsePairStatus(std::string_view json) {
  const std::optional<base::DictValue> dict = ParseDict(json);
  const std::string* status = dict ? dict->FindString("status") : nullptr;
  if (!status) {
    return std::nullopt;
  }
  if (*status == "installed") {
    return PairStatus::kInstalled;
  }
  if (*status == "supported") {
    return PairStatus::kSupported;
  }
  if (*status == "unsupported") {
    return PairStatus::kUnsupported;
  }
  return std::nullopt;
}

std::vector<std::string> ParseLanguages(std::string_view json) {
  std::vector<std::string> out;
  const std::optional<base::DictValue> dict = ParseDict(json);
  const base::ListValue* list = dict ? dict->FindList("languages") : nullptr;
  if (!list) {
    return out;
  }
  for (const base::Value& tag : *list) {
    // Only what the bridge's language() takes: a base language and short subtags.
    if (tag.is_string() && tag.GetString().size() <= 24 &&
        !MacLanguage(tag.GetString()).empty() && out.size() < 200) {
      out.push_back(tag.GetString());
    }
  }
  return out;
}

std::optional<TextBatch> ParseBatch(const base::Value& value) {
  const base::DictValue* dict = value.GetIfDict();
  const base::ListValue* list = dict ? dict->FindList("texts") : nullptr;
  if (!list) {
    return std::nullopt;
  }
  TextBatch out;
  out.written = std::max(0, dict->FindInt("written").value_or(0));
  size_t bytes = 0;
  for (const base::Value& text : *list) {
    // The page script counts by position, so nothing is skipped: a batch with junk in it is no batch.
    if (!text.is_string()) {
      return std::nullopt;
    }
    bytes += text.GetString().size();
    if (out.texts.size() >= kMaxBatchTexts || bytes > kMaxBatchBytes) {
      break;
    }
    out.texts.push_back(text.GetString());
  }
  return out;
}

}  // namespace clu
