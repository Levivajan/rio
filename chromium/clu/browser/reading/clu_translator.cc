// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/reading/clu_translator.h"

#include <array>
#include <optional>
#include <set>

#include "base/command_line.h"
#include "base/containers/span.h"
#include "base/files/file.h"
#include "base/files/file_util.h"
#include "base/files/scoped_file.h"
#include "base/functional/bind.h"
#include "base/memory/ref_counted.h"
#include "base/no_destructor.h"
#include "base/process/launch.h"
#include "base/process/process.h"
#include "base/strings/string_view_util.h"
#include "base/synchronization/lock.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/thread_annotations.h"
#include "build/build_config.h"

#if BUILDFLAG(IS_MAC)
#include "base/apple/bundle_locations.h"
#include "base/mac/mac_util.h"
#endif

namespace clu {

namespace {

constexpr int kFirstMacos = 26;
// A helper that writes this much without a line break is broken.
constexpr size_t kMaxLine = 1024 * 1024;

constexpr base::TaskTraits kTraits = {
    base::MayBlock(), base::WithBaseSyncPrimitives(),
    base::TaskPriority::USER_VISIBLE,
    base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN};

base::FilePath& TestHelper() {
  static base::NoDestructor<base::FilePath> path;
  return *path;
}

base::FilePath HelperPath() {
  if (!TestHelper().empty()) {
    return TestHelper();
  }
#if BUILDFLAG(IS_MAC)
  return base::apple::OuterBundlePath()
      .Append("Contents")
      .Append("Helpers")
      .Append("rio-translate");
#else
  return base::FilePath();
#endif
}

std::string Ask(const base::FilePath& helper, std::vector<std::string> args) {
  if (!base::PathExists(helper)) {
    return std::string();
  }
  base::CommandLine command(helper);
  for (const std::string& arg : args) {
    command.AppendArg(arg);
  }
  std::string out;
  int code = -1;
  if (!base::GetAppOutputWithExitCode(command, &out, &code) || code != 0) {
    return std::string();
  }
  return out;
}

std::vector<std::string>& CachedLanguages() {
  static base::NoDestructor<std::vector<std::string>> languages;
  return *languages;
}

std::set<std::pair<std::string, std::string>>& InstalledPairs() {
  static base::NoDestructor<std::set<std::pair<std::string, std::string>>>
      pairs;
  return *pairs;
}

}  // namespace

bool CanTranslateHere() {
  if (!TestHelper().empty()) {
    return true;
  }
#if BUILDFLAG(IS_MAC)
  return base::mac::MacOSMajorVersion() >= kFirstMacos;
#else
  return false;
#endif
}

void SetTranslatorHelperForTesting(const base::FilePath& path) {
  TestHelper() = path;
  CachedLanguages().clear();
  InstalledPairs().clear();
}

void GetTranslatorLanguages(
    base::OnceCallback<void(const std::vector<std::string>&)> reply) {
  if (!CanTranslateHere() || !CachedLanguages().empty()) {
    std::move(reply).Run(CachedLanguages());
    return;
  }
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, kTraits,
      base::BindOnce(&Ask, HelperPath(), std::vector<std::string>{"languages"}),
      base::BindOnce(
          [](base::OnceCallback<void(const std::vector<std::string>&)> reply,
             std::string json) {
            CachedLanguages() = ParseLanguages(json);
            std::move(reply).Run(CachedLanguages());
          },
          std::move(reply)));
}

void GetPairStatus(const std::string& source,
                   const std::string& target,
                   base::OnceCallback<void(PairStatus)> reply) {
  if (!CanTranslateHere()) {
    std::move(reply).Run(PairStatus::kUnsupported);
    return;
  }
  if (InstalledPairs().contains({source, target})) {
    std::move(reply).Run(PairStatus::kInstalled);
    return;
  }
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, kTraits,
      base::BindOnce(&Ask, HelperPath(),
                     std::vector<std::string>{"status", source, target}),
      base::BindOnce(
          [](std::string source, std::string target,
             base::OnceCallback<void(PairStatus)> reply, std::string json) {
            const PairStatus status =
                ParsePairStatus(json).value_or(PairStatus::kUnsupported);
            if (status == PairStatus::kInstalled) {
              InstalledPairs().emplace(std::move(source), std::move(target));
            }
            std::move(reply).Run(status);
          },
          source, target, std::move(reply)));
}

// Lives on a pool thread while the helper runs; Cancel() comes from the UI thread.
class CluTranslation::Core : public base::RefCountedThreadSafe<CluTranslation::Core> {
 public:
  Core(TextsCallback on_texts, DoneCallback on_done)
      : on_texts_(std::move(on_texts)), on_done_(std::move(on_done)) {}

  void Run(base::FilePath helper, std::string request, int count) {
    const TranslationProblem problem = Translate(helper, request, count);
    ui_->PostTask(FROM_HERE, base::BindOnce(&Core::Done, this, problem));
  }

  // The UI thread: nothing runs after this, and the helper ends.
  void Cancel() {
    on_texts_.Reset();
    on_done_.Reset();
    base::AutoLock lock(lock_);
    cancelled_ = true;
    if (process_.IsValid()) {
      process_.Terminate(/*exit_code=*/0, /*wait=*/false);
    }
  }

 private:
  friend class base::RefCountedThreadSafe<Core>;
  ~Core() = default;

  TranslationProblem Translate(const base::FilePath& helper,
                               const std::string& request,
                               int count) {
    base::ScopedFD child_in, to_child, from_child, child_out;
    if (!base::PathExists(helper) || !base::CreatePipe(&child_in, &to_child) ||
        !base::CreatePipe(&from_child, &child_out)) {
      return TranslationProblem::kFailed;
    }
    base::CommandLine command(helper);
    command.AppendArg("translate");
    base::LaunchOptions options;
    options.fds_to_remap.emplace_back(child_in.get(), 0);
    options.fds_to_remap.emplace_back(child_out.get(), 1);
    {
      base::AutoLock lock(lock_);
      if (cancelled_) {
        return TranslationProblem::kNone;
      }
      process_ = base::LaunchProcess(command, options);
      if (!process_.IsValid()) {
        return TranslationProblem::kFailed;
      }
    }
    child_in.reset();
    child_out.reset();
    // The helper reads all of it before it writes, so neither side waits on a full pipe. One that is gone already fails
    // the write; what it said is still read below.
    base::File(std::move(to_child))
        .WriteAtCurrentPosAndCheck(base::as_byte_span(request));
    const TranslationProblem problem =
        Read(base::File(std::move(from_child)), count);
    base::Process process;
    {
      // Taken out first: a Cancel() during the wait must not end a process id that may be someone else's by then.
      base::AutoLock lock(lock_);
      process = std::move(process_);
    }
    if (problem != TranslationProblem::kNone) {
      // Its last line is read, or was junk: either way it has nothing more to say.
      process.Terminate(/*exit_code=*/0, /*wait=*/false);
    }
    int exit_code = 0;
    process.WaitForExit(&exit_code);
    return problem;
  }

  TranslationProblem Read(base::File out, int count) {
    std::string buffer;
    std::array<uint8_t, 16 * 1024> chunk;
    while (std::optional<size_t> size = out.ReadAtCurrentPosNoBestEffort(chunk)) {
      if (*size == 0) {
        break;
      }
      buffer.append(base::as_string_view(base::span(chunk).first(*size)));
      Texts texts;
      std::optional<TranslationProblem> end;
      for (const std::string& line : TakeLines(buffer)) {
        TranslatorLine parsed = ParseTranslatorLine(line, count);
        if (parsed.kind == TranslatorLine::Kind::kText) {
          texts.emplace_back(parsed.index, std::move(parsed.text));
        } else if (parsed.kind != TranslatorLine::Kind::kJunk) {
          end = parsed.problem;
          break;
        }
      }
      if (!texts.empty()) {
        ui_->PostTask(FROM_HERE,
                      base::BindOnce(&Core::Send, this, std::move(texts)));
      }
      if (end) {
        return *end;
      }
      if (buffer.size() > kMaxLine) {
        break;
      }
    }
    // It ended without its last line.
    return TranslationProblem::kFailed;
  }

  void Send(Texts texts) {
    if (on_texts_) {
      on_texts_.Run(std::move(texts));
    }
  }
  void Done(TranslationProblem problem) {
    if (on_done_) {
      // The reply may destroy the CluTranslation, and Cancel() this; the task holds a reference meanwhile.
      std::move(on_done_).Run(problem);
    }
  }

  // Read, run and reset on the UI thread only.
  TextsCallback on_texts_;
  DoneCallback on_done_;
  const scoped_refptr<base::SequencedTaskRunner> ui_ =
      base::SequencedTaskRunner::GetCurrentDefault();
  base::Lock lock_;
  bool cancelled_ GUARDED_BY(lock_) = false;
  base::Process process_ GUARDED_BY(lock_);
};

CluTranslation::CluTranslation(const std::string& source,
                               const std::string& target,
                               const std::vector<std::string>& texts,
                               TextsCallback on_texts,
                               DoneCallback on_done)
    : core_(base::MakeRefCounted<Core>(std::move(on_texts),
                                       std::move(on_done))) {
  base::ThreadPool::PostTask(
      FROM_HERE, kTraits,
      base::BindOnce(&Core::Run, core_, HelperPath(),
                     TranslateRequest(source, target, texts),
                     static_cast<int>(texts.size())));
}

CluTranslation::~CluTranslation() {
  core_->Cancel();
}

}  // namespace clu
