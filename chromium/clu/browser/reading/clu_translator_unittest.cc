// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/reading/clu_translator.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace clu {
namespace {

// A shell script stands in for rio-translate: these are about the process and its pipes, not about Apple's words.
class CluTranslatorTest : public testing::Test {
 public:
  void SetUp() override { ASSERT_TRUE(dir_.CreateUniqueTempDir()); }
  void TearDown() override {
    task_environment_.RunUntilIdle();
    SetTranslatorHelperForTesting(base::FilePath());
  }

  void UseHelper(const std::string& script) {
    const base::FilePath path = dir_.GetPath().AppendASCII("rio-translate");
    ASSERT_TRUE(base::WriteFile(path, "#!/bin/sh\n" + script));
    ASSERT_TRUE(base::SetPosixFilePermissions(path, 0755));
    SetTranslatorHelperForTesting(path);
  }

  TranslationProblem Translate(std::vector<std::string> texts,
                               CluTranslation::Texts* out) {
    base::test::TestFuture<TranslationProblem> done;
    CluTranslation job("fr", "en", texts,
                       base::BindLambdaForTesting([&](CluTranslation::Texts t) {
                         for (auto& entry : t) {
                           out->push_back(std::move(entry));
                         }
                       }),
                       done.GetCallback());
    return done.Get();
  }

 protected:
  base::test::TaskEnvironment task_environment_;
  base::ScopedTempDir dir_;
};

TEST_F(CluTranslatorTest, TextsComeByIndexAndThenTheEnd) {
  UseHelper(
      "[ \"$1\" = translate ] || exit 64\n"
      "cat > /dev/null\n"
      "echo '{\"i\":1,\"t\":\"World\"}'\n"
      "echo 'junk'\n"
      "echo '{\"i\":7,\"t\":\"Outside\"}'\n"
      "echo '{\"i\":0,\"t\":\"Hello\"}'\n"
      "echo '{\"done\":true}'\n");
  CluTranslation::Texts out;
  EXPECT_EQ(Translate({"Bonjour", "Monde"}, &out), TranslationProblem::kNone);
  EXPECT_EQ(out, (CluTranslation::Texts{{1, "World"}, {0, "Hello"}}));
}

TEST_F(CluTranslatorTest, ALongRequestReachesTheHelperWhole) {
  UseHelper(
      "size=$(wc -c | tr -d ' ')\n"
      "echo \"{\\\"i\\\":0,\\\"t\\\":\\\"$size\\\"}\"\n"
      "echo '{\"done\":true}'\n");
  const std::vector<std::string> texts = {std::string(300000, 'a')};
  CluTranslation::Texts out;
  EXPECT_EQ(Translate(texts, &out), TranslationProblem::kNone);
  ASSERT_EQ(out.size(), 1u);
  EXPECT_EQ(out[0].second,
            std::to_string(TranslateRequest("fr", "en", texts).size()));
}

TEST_F(CluTranslatorTest, AnErrorOrAnEarlyEndIsAProblem) {
  CluTranslation::Texts out;
  UseHelper("cat > /dev/null\necho '{\"error\":\"not-installed\"}'\n");
  EXPECT_EQ(Translate({"a"}, &out), TranslationProblem::kNotInstalled);
  UseHelper("cat > /dev/null\necho '{\"i\":0,\"t\":\"A\"}'\n");
  EXPECT_EQ(Translate({"a"}, &out), TranslationProblem::kFailed);
  SetTranslatorHelperForTesting(dir_.GetPath().AppendASCII("missing"));
  EXPECT_EQ(Translate({"a"}, &out), TranslationProblem::kFailed);
}

TEST_F(CluTranslatorTest, DestroyingAJobEndsItsProcessAndItsCallbacks) {
  // It would run for a minute; RunUntilIdle() in TearDown waits for the pool, so the test hangs unless it is ended.
  UseHelper("echo '{\"i\":0,\"t\":\"A\"}'\nexec sleep 60\n");
  base::RunLoop first;
  bool done = false;
  auto job = std::make_unique<CluTranslation>(
      "fr", "en", std::vector<std::string>{"a"},
      base::BindLambdaForTesting(
          [&](CluTranslation::Texts) { first.Quit(); }),
      base::BindLambdaForTesting([&](TranslationProblem) { done = true; }));
  first.Run();
  job.reset();
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(done);
}

TEST_F(CluTranslatorTest, OnlyInstalledPairsAreRemembered) {
  UseHelper("echo '{\"status\":\"supported\"}'\n");
  base::test::TestFuture<PairStatus> status;
  GetPairStatus("fr", "en", status.GetCallback());
  EXPECT_EQ(status.Take(), PairStatus::kSupported);
  // The language arrived in System Settings: the same helper now says so.
  ASSERT_TRUE(base::WriteFile(dir_.GetPath().AppendASCII("rio-translate"),
                              "#!/bin/sh\necho '{\"status\":\"installed\"}'\n"));
  GetPairStatus("fr", "en", status.GetCallback());
  EXPECT_EQ(status.Take(), PairStatus::kInstalled);
  ASSERT_TRUE(base::WriteFile(dir_.GetPath().AppendASCII("rio-translate"),
                              "#!/bin/sh\nexit 1\n"));
  GetPairStatus("fr", "en", status.GetCallback());
  EXPECT_EQ(status.Take(), PairStatus::kInstalled);
  GetPairStatus("de", "en", status.GetCallback());
  EXPECT_EQ(status.Take(), PairStatus::kUnsupported);
}

TEST_F(CluTranslatorTest, LanguagesAreAskedOnce) {
  UseHelper("echo '{\"languages\":[\"en\",\"fr\"]}'\n");
  base::test::TestFuture<const std::vector<std::string>&> languages;
  GetTranslatorLanguages(languages.GetCallback());
  EXPECT_EQ(languages.Take(), (std::vector<std::string>{"en", "fr"}));
  ASSERT_TRUE(base::DeleteFile(dir_.GetPath().AppendASCII("rio-translate")));
  GetTranslatorLanguages(languages.GetCallback());
  EXPECT_EQ(languages.Take(), (std::vector<std::string>{"en", "fr"}));
}

}  // namespace
}  // namespace clu
