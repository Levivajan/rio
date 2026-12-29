// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_READING_CLU_READING_RULES_H_
#define CLU_BROWSER_READING_CLU_READING_RULES_H_

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/values.h"

class GURL;

// Reader and page translation, the parts with no browser objects: what state publishes, the
// language names of pages against those of macOS, when Rio offers to translate, and the lines rio-translate reads and
// writes.
namespace clu {

// TranslationState in src/shared/state/reading.ts.
enum class TranslationStatus { kNone, kOffer, kTranslating, kTranslated };
enum class TranslationProblem {
  kNone,
  kOldMacos,
  kNotInstalled,
  kUnsupported,
  kNoText,
  kFailed,
};

struct TranslationSnapshot {
  // Empty when Rio can't tell the page's language.
  std::string source;
  std::string target;
  TranslationStatus status = TranslationStatus::kNone;
  TranslationProblem problem = TranslationProblem::kNone;
  // Whole percent, so a publish skips a tab that moved by less.
  int percent = 0;
  bool always_language = false;
  bool never_language = false;
  bool never_site = false;

  friend bool operator==(const TranslationSnapshot&,
                         const TranslationSnapshot&) = default;
};

struct ReadingSnapshot {
  bool reader_available = false;
  bool reader_on = false;
  // nullopt on a page with nothing to translate (Rio's own pages).
  std::optional<TranslationSnapshot> translation;

  friend bool operator==(const ReadingSnapshot&,
                         const ReadingSnapshot&) = default;
};

// TabState.reader and TabState.translation.
base::DictValue ReaderValue(const ReadingSnapshot& s);
base::Value TranslationValue(const ReadingSnapshot& s);

// Reader can be asked for on any web page.
bool IsReadableUrl(const GURL& url);
// Reader is offered on a page that is not a site's front page: those list articles, they are none.
bool OffersReader(const GURL& url);

// A page's language (Chromium's code, or a tag from its lang attribute) as macOS names it: "zh-CN" is "zh", "zh-HK" is
// "zh-TW", "iw" is "he", "pt-BR" is "pt". Empty for none ("und", junk).
std::string MacLanguage(std::string_view language);
// The code Chromium's translate rules keep for a macOS language: "zh" is "zh-CN", the rest as they are.
std::string ChromiumLanguage(std::string_view mac_language);
// "en-GB" and "en" are one language to a reader; "zh" and "zh-TW" are two.
bool SameLanguage(std::string_view a, std::string_view b);

// What to translate `source` into: `chosen` (translate.target) when set, else the first of the person's languages
// (`reads`, Chromium's intl.accept_languages, comma separated) that the Mac translates and the page isn't in, else
// "en". `supported` is rio-translate's list; empty accepts any.
std::string TargetLanguage(std::string_view chosen,
                           std::string_view reads,
                           std::string_view source,
                           const std::vector<std::string>& supported);
// True when `source` is one of `reads`.
bool ReadsLanguage(std::string_view reads, std::string_view source);

struct OfferInput {
  std::string source;
  std::string target;
  std::string reads;
  // translate.offer.
  bool offer = true;
  // The page says not to (<meta name="google" content="notranslate">).
  bool no_translate = false;
  bool always_language = false;
  bool never_language = false;
  bool never_site = false;
};
// Whether to offer; an always-translate language is offered even with offers off, since the person asked for it.
bool ShouldOffer(const OfferInput& input);

// rio-translate's stdin for `texts`.
std::string TranslateRequest(std::string_view source,
                             std::string_view target,
                             const std::vector<std::string>& texts);

// One line of `rio-translate translate`.
struct TranslatorLine {
  enum class Kind { kJunk, kText, kDone, kError };
  TranslatorLine();
  TranslatorLine(TranslatorLine&&);
  TranslatorLine& operator=(TranslatorLine&&);
  ~TranslatorLine();
  Kind kind = Kind::kJunk;
  int index = 0;
  std::string text;
  TranslationProblem problem = TranslationProblem::kNone;
};
// `count`: how many texts were asked for; an index outside them is junk.
TranslatorLine ParseTranslatorLine(std::string_view line, int count);

// The complete lines of `buffer`, which keeps the rest.
std::vector<std::string> TakeLines(std::string& buffer);

enum class PairStatus { kInstalled, kSupported, kUnsupported };
std::optional<PairStatus> ParsePairStatus(std::string_view json);
std::vector<std::string> ParseLanguages(std::string_view json);

// The texts of the page script's collect(); junk entries drop.
inline constexpr size_t kMaxBatchTexts = 1500;
inline constexpr size_t kMaxBatchBytes = 1024 * 1024;
struct TextBatch {
  TextBatch();
  TextBatch(TextBatch&&);
  TextBatch& operator=(TextBatch&&);
  ~TextBatch();
  std::vector<std::string> texts;
  // How many of the page's texts are translated already.
  int written = 0;
};
std::optional<TextBatch> ParseBatch(const base::Value& value);

}  // namespace clu

#endif  // CLU_BROWSER_READING_CLU_READING_RULES_H_
