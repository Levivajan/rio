// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_READING_CLU_TRANSLATOR_H_
#define CLU_BROWSER_READING_CLU_TRANSLATOR_H_

#include <string>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "clu/browser/reading/clu_reading_rules.h"

// Runs rio-translate (clu_translator_helper.swift), Apple's on-device translation, off the UI thread. All of it is
// called on the UI thread.
namespace clu {

// False before macOS 26, where Apple's framework translates only from a SwiftUI view, or without the helper.
bool CanTranslateHere();

// The languages this Mac translates, asked once per run; empty when it can't.
void GetTranslatorLanguages(
    base::OnceCallback<void(const std::vector<std::string>&)> reply);

// Whether `source` to `target` is ready. Only "installed" is remembered: a language can be added at any time.
void GetPairStatus(const std::string& source,
                   const std::string& target,
                   base::OnceCallback<void(PairStatus)> reply);

// One run of the helper over one batch. Destroying it ends its process and no callback runs after that.
class CluTranslation {
 public:
  using Texts = std::vector<std::pair<int, std::string>>;
  // Translations by index, as they come.
  using TextsCallback = base::RepeatingCallback<void(Texts)>;
  // Once, last: kNone when every text was done.
  using DoneCallback = base::OnceCallback<void(TranslationProblem)>;

  CluTranslation(const std::string& source,
                 const std::string& target,
                 const std::vector<std::string>& texts,
                 TextsCallback on_texts,
                 DoneCallback on_done);
  CluTranslation(const CluTranslation&) = delete;
  CluTranslation& operator=(const CluTranslation&) = delete;
  ~CluTranslation();

 private:
  class Core;
  scoped_refptr<Core> core_;
};

// Tests: an executable that answers as rio-translate does, on any macOS. An empty path puts the real one back.
void SetTranslatorHelperForTesting(const base::FilePath& path);

}  // namespace clu

#endif  // CLU_BROWSER_READING_CLU_TRANSLATOR_H_
