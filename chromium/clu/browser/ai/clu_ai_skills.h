// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_AI_CLU_AI_SKILLS_H_
#define CLU_BROWSER_AI_CLU_AI_SKILLS_H_

#include <optional>
#include <string>
#include <string_view>

#include "clu/browser/settings/clu_settings_registry.h"

// The rules of Skills in the command bar (beta.skills) and Ask this page in the find bar (beta.askOnPage). Pure, so
// clu_unittests covers them.
namespace clu {

// The beta switches are kBetaSkillsKey and kBetaAskOnPageKey (clu_settings_registry.h): off unless stored as true, and
// held in this release.

// The most page text rio-ai reads (clu_ai_helper.swift kMaxInput); longer text goes to the Ask assistant.
inline constexpr size_t kMaxModelText = 6000;
// The most page text read from a page, in UTF-16 units (the assistant hand-off is cut further by the bar).
inline constexpr size_t kMaxPageText = 20000;

// The skill's text fits the on-device model: not empty and at most kMaxModelText characters after trimming.
bool SkillFitsModel(std::string_view text);

// A find bar text that reads as a question for Ask this page: at most 500 UTF-16 units, and either ending with "?" or
// holding at least three words.
bool IsPageQuestion(std::u16string_view text);

// rio-ai skill's one-line answer back as lines: "\n" is a line break and "\\" a backslash (any other backslash stays).
// Each line is trimmed and blank lines dropped, so "- Preheat\n\n - Mix " reads "- Preheat\n- Mix".
std::string SkillAnswerLines(std::string_view answer);

// rio-ai ask's answer "<answer> || <sentence>": the answer, and the sentence only when the page text holds it (a
// sentence the model made up gives an empty quote; one cut short still counts by its first eight words). Nullopt for an
// empty answer or an apology.
struct PageAnswer {
  std::string text;
  std::string quote;
};
std::optional<PageAnswer> ParsePageAnswer(std::string_view answer,
                                          std::string_view page_text);

}  // namespace clu

#endif  // CLU_BROWSER_AI_CLU_AI_SKILLS_H_
