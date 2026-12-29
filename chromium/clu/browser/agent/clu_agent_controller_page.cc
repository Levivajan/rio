// Copyright 2026 The Rio Authors. All rights reserved.

// CluAgentController's tools on one page: reading it, going places, and every action through its checks
//. OnTab already asked for the space, holds the tab and found its page live.

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/i18n/case_conversion.h"
#include "base/memory/ref_counted.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/uuid.h"
#include "base/functional/callback_helpers.h"
#include "chrome/browser/profiles/profile.h"
#include "clu/browser/agent/clu_agent_capture.h"
#include "clu/browser/agent/clu_agent_controller.h"
#include "clu/browser/agent/clu_agent_downloads.h"
#include "clu/browser/agent/clu_agent_input.h"
#include "clu/browser/agent/clu_agent_notes.h"
#include "clu/browser/agent/clu_agent_scripts.h"
#include "clu/browser/agent/clu_agent_sessions.h"
#include "clu/browser/agent/clu_agent_text.h"
#include "clu/browser/agent/clu_agent_tools.h"
#include "clu/browser/ui/webui/clu_tab_id.h"
#include "components/download/public/common/download_item.h"
#include "components/download/public/common/download_url_parameters.h"
#include "components/download/public/common/simple_download_manager.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "content/public/browser/download_item_utils.h"
#include "content/public/browser/download_manager.h"
#include "content/public/browser/download_request_utils.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/reload_type.h"
#include "content/public/browser/web_contents.h"
#include "net/base/net_errors.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "ui/base/page_transition_types.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect_f.h"

namespace clu {
namespace {

// The biggest screenshot and PDF an agent gets, encoded.
constexpr size_t kMaxScreenshotBytes = 8 * 1024 * 1024;
constexpr size_t kMaxPdfBytes = 20 * 1024 * 1024;
// The tallest page a full screenshot shows at full size; a taller one is scaled down to it.
constexpr double kMaxShotHeight = 8000;
// How long an action's page gets to react before Rio looks at what changed, and to load what the action opened.
constexpr base::TimeDelta kSettle = base::Milliseconds(300);
constexpr base::TimeDelta kSettleLoading = base::Milliseconds(2500);
constexpr base::TimeDelta kPoll = base::Milliseconds(250);
constexpr base::TimeDelta kLoadWait = base::Seconds(15);

constexpr char kAsksDownload[] = "Rio is asking the user whether to save it. downloads lists it once they allow it.";

constexpr net::NetworkTrafficAnnotationTag kDownloadAnnotation =
    net::DefineNetworkTrafficAnnotation("rio_agent_download", R"(
      semantics {
        sender: "Let agents use Rio"
        description:
          "Downloads a file an agent asked for, as the page it works on would."
        trigger: "An agent the user allowed calls the download tool."
        data: "The page's cookies for the file's site, as a link's download sends."
        destination: WEBSITE
      }
      policy {
        cookies_allowed: YES
        cookies_store: "user"
        setting: "Settings, AI: Let agents use Rio, off by default."
        policy_exception_justification: "Off by default."
      })");

std::string NewGen() {
  return base::Uuid::GenerateRandomV4().AsLowercaseString();
}

void Later(base::OnceClosure task, base::TimeDelta delay) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(FROM_HERE, std::move(task), delay);
}

bool IsLoading(content::WebContents* contents) {
  return contents->IsLoading() || contents->GetController().GetPendingEntry();
}

bool IsErrorPage(content::WebContents* contents) {
  content::NavigationEntry* entry = contents->GetController().GetLastCommittedEntry();
  return entry && entry->GetPageType() == content::PAGE_TYPE_ERROR;
}

// What the frames showed counts as the page's own: a sign-in form in one pauses what is done on the page.
AgentTabFacts FactsWithFrames(AgentTabFacts facts, const std::vector<AgentFrame>& frames) {
  for (const AgentFrame& frame : frames) {
    AddAgentFrameFacts(facts.frames, frame.page);
    facts.blocked += frame.blocked;
    if (frame.number && frame.answered) {
      facts.frame_gens.insert_or_assign(frame.number, frame.gen);
      facts.targets.insert(frame.targets.begin(), frame.targets.end());
      facts.frame_lines.insert(facts.frame_lines.end(), frame.lines.begin(), frame.lines.end());
    }
  }
  AddAgentFrameFacts(facts.page, facts.frames);
  return facts;
}

std::string ErrorOf(const base::Value& value) {
  const std::string* error = value.is_dict() ? value.GetDict().FindString("error") : nullptr;
  return error ? *error : std::string("The page did not answer");
}

base::Value ImageResult(std::string base64, std::string_view note) {
  base::ListValue content;
  content.Append(base::DictValue().Set("type", "image").Set("mimeType", "image/png").Set("data", std::move(base64)));
  if (!note.empty()) {
    content.Append(base::DictValue().Set("type", "text").Set("text", note));
  }
  return base::Value(base::DictValue().Set("content", std::move(content)));
}

// Downloads `url` as the page would, once the user allowed it. The page's own `name` and `referrer` go with it.
void StartDownload(content::WebContents* contents, const GURL& url, const GURL& referrer, const std::string& name) {
  std::unique_ptr<download::DownloadUrlParameters> params =
      content::DownloadRequestUtils::CreateDownloadForWebContentsMainFrame(contents, url, kDownloadAnnotation);
  params->set_content_initiated(false);
  if (referrer.is_valid()) {
    params->set_referrer(referrer);
  }
  if (!name.empty()) {
    params->set_suggested_name(base::UTF8ToUTF16(name));
  }
  const std::string guid = base::Uuid::GenerateRandomV4().AsLowercaseString();
  params->set_guid(guid);
  CluAgentDownloadWatch::Allow(guid);
  contents->GetBrowserContext()->GetDownloadManager()->DownloadUrl(std::move(params));
}

// Words of `text`, ignoring case.
bool Holds(std::u16string_view text, const std::string& words) {
  return base::i18n::FoldCase(text).find(base::i18n::FoldCase(base::UTF8ToUTF16(words))) != std::u16string::npos;
}

// What the user is asked to allow, resolved off the UI thread, or why not.
base::expected<std::vector<std::string>, std::string> ResolveFiles(std::vector<std::string> files) {
  std::vector<std::string> out;
  const std::string home = base::GetHomeDir().value();
  for (const std::string& file : files) {
    const base::FilePath path = base::MakeAbsoluteFilePath(base::FilePath(file));
    if (path.empty() || base::DirectoryExists(path) || !base::PathIsReadable(path)) {
      return base::unexpected(base::StrCat({"No file Rio can read at ", TruncateAgentText(file, 300)}));
    }
    if (const std::string why = AgentUploadProblem(path.value(), home); !why.empty()) {
      return base::unexpected(why);
    }
    out.push_back(path.value());
  }
  if (AgentFilesText(out).size() > kAgentMaxFilesText) {
    return base::unexpected("Those names are too long for the user to check together. Upload fewer files at once.");
  }
  return out;
}

}  // namespace

CluAgentController::Step::Step() = default;
CluAgentController::Step::Step(Step&&) = default;
CluAgentController::Step& CluAgentController::Step::operator=(Step&&) = default;
CluAgentController::Step::~Step() = default;

CluAgentController::Settled::Settled() = default;
CluAgentController::Settled::Settled(Settled&&) = default;
CluAgentController::Settled& CluAgentController::Settled::operator=(Settled&&) = default;
CluAgentController::Settled::~Settled() = default;

void CluAgentController::ShareWithDialog(Call& call, CluAgentPage& page) {
  auto answer = base::MakeRefCounted<AgentAnswer>(std::move(call.done));
  // Attached now, so a dialog the call brings up is seen.
  page.devtools();
  page.AnswerOnDialog(answer);
  call.done = base::BindOnce(
      [](scoped_refptr<AgentAnswer> answer, base::Value result) {
        if (answer->data) {
          std::move(answer->data).Run(std::move(result));
        }
      },
      std::move(answer));
}

void CluAgentController::OnPage(Call call, CluAgentPage& page) {
  // These need nothing of the page itself, so they answer while a dialog is open too.
  if (call.tool == "console" || call.tool == "network") {
    std::string text;
    if (call.tool == "console") {
      const std::string* level = call.args.FindString("level");
      const int least = !level ? 0 : *level == "error" ? 3 : *level == "warning" ? 2 : 1;
      constexpr std::array<std::string_view, 4> kNames = {"verbose", "info", "warning", "error"};
      for (const CluAgentPage::ConsoleRow& row : page.console()) {
        if (row.level >= least) {
          base::StrAppend(&text, {kNames[row.level], ": ", row.text, "\n"});
        }
      }
      if (text.empty()) {
        text = "Nothing in the console since this session began to use the tab. reload shows what the page writes as it loads.";
      }
    } else {
      const std::string* find = call.args.FindString("find");
      const bool failed = call.args.FindBool("failed").value_or(false);
      for (const CluAgentPage::RequestRow& row : page.requests()) {
        if ((!failed || row.failed) && (!find || Holds(base::UTF8ToUTF16(row.url), *find))) {
          base::StrAppend(&text, {row.status, " ", row.method, " ", row.type, " ", row.url, "\n"});
        }
      }
      if (text.empty()) {
        text = "No request since this session began to use the tab. reload shows what the page loads.";
      }
    }
    CluAgentSessions::Get().Log(call.session, call.tool, call.tab_id, "read");
    std::move(call.done).Run(AgentTextResult(text));
    return;
  }
  if (call.tool == "dialog") {
    AnswerDialog(std::move(call), page);
    return;
  }
  if (call.tool == "downloads") {
    Downloads(std::move(call), page);
    return;
  }
  if (call.tool == "notes") {
    Notes(std::move(call), page);
    return;
  }
  if (call.tool == "handoff") {
    Handoff(std::move(call), page);
    return;
  }
  if (call.tool == "screenshot") {
    Screenshot(std::move(call), page);
    return;
  }
  if (page.dialog()) {
    std::move(call.done).Run(AgentTextResult(page.DialogText(), true));
    return;
  }
  ShareWithDialog(call, page);
  if (call.tool == "navigate" || call.tool == "back" || call.tool == "forward" || call.tool == "reload") {
    Go(std::move(call), page);
  } else if (call.tool == "wait") {
    Wait(std::move(call), page);
  } else if (call.tool == "read") {
    Read(std::move(call), page);
  } else if (call.tool == "snapshot") {
    Snapshot(std::move(call), page);
  } else if (call.tool == "pdf") {
    Pdf(std::move(call), page);
  } else if (call.tool == "styles") {
    Styles(std::move(call), page);
  } else if (call.tool == "emulate") {
    Emulate(std::move(call), page);
  } else if (call.tool == "download") {
    Download(std::move(call), page);
  } else if (IsAgentActionTool(call.tool)) {
    base::expected<AgentAction, std::string> action = ParseAgentAction(call.tool, call.args);
    if (!action.has_value()) {
      std::move(call.done).Run(AgentTextResult(action.error(), true));
      return;
    }
    Step step;
    step.session = call.session;
    step.tab_id = call.tab_id;
    step.space_id = call.space_id;
    step.action = std::move(*action);
    step.done = std::move(call.done);
    if (step.action.tool == "upload") {
      base::ThreadPool::PostTaskAndReplyWithResult(
          FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
          base::BindOnce(&ResolveFiles, step.action.files),
          base::BindOnce(
              [](Step step, base::expected<std::vector<std::string>, std::string> files) {
                CluAgentController& self = CluAgentController::Get();
                CluAgentPage* page = self.PageOf(step.tab_id);
                if (!files.has_value() || !page || !self.MayStillAnswer(step.session, step.tab_id, step.space_id)) {
                  std::move(step.done).Run(AgentTextResult(files.has_value() ? "Stopped by the user" : files.error(), true));
                  return;
                }
                step.action.files = std::move(*files);
                self.Check(std::move(step), *page);
              },
              std::move(step)));
      return;
    }
    Check(std::move(step), page);
  } else {
    std::move(call.done).Run(AgentTextResult(base::StrCat({"Rio has no tool named ", call.tool}), true));
  }
}

// ---- reading ---------------------------------------------------------------------------------------------------------

void CluAgentController::Look(CluAgentPage& page,
                              const AgentSnapshotArgs& args,
                              Looked next) {
  // The frames first: a password or card field in one counts the moment the page's refs do.
  page.ReadFrames(0, args.urls,
                  base::BindOnce(
                      [](base::WeakPtr<CluAgentPage> page, AgentSnapshotArgs args, Looked next,
                         std::optional<std::vector<AgentFrame>> frames) {
                        if (!page || !frames) {
                          std::move(next).Run("The page changed. Take a new snapshot.", {});
                          return;
                        }
                        CluAgentController::Get().LookAtPage(*page, args, std::move(*frames), std::move(next));
                      },
                      page.GetWeakPtr(), args, std::move(next)));
}

void CluAgentController::LookAtPage(CluAgentPage& page,
                                    const AgentSnapshotArgs& args,
                                    std::vector<AgentFrame> frames,
                                    Looked next) {
  // A token no other snapshot in any document has: the pin and act scripts act only on refs of the snapshot whose facts
  // were checked.
  std::string gen = NewGen();
  std::u16string script = AgentScriptCall(
      kSnapshotScript,
      {base::Value(gen),
       base::Value(base::DictValue().Set("root", args.ref).Set("visible", args.visible).Set("urls", args.urls))});
  page.Run(std::move(script),
           base::BindOnce(
               [](base::WeakPtr<CluAgentPage> page, std::string gen, std::vector<AgentFrame> frames, Looked next,
                  base::Value value) {
                 if (!page || !value.is_dict() || value.GetDict().FindString("error")) {
                   std::move(next).Run(ErrorOf(value), {});
                   return;
                 }
                 page->facts() = FactsWithFrames(AgentTabFactsFrom(std::move(gen), value.GetDict()), frames);
                 std::move(next).Run(std::string(), std::move(frames));
               },
               page.GetWeakPtr(), std::move(gen), std::move(frames), std::move(next)));
}

void CluAgentController::Snapshot(Call call, CluAgentPage& page) {
  base::expected<AgentSnapshotArgs, std::string> args = ParseAgentSnapshotArgs(call.args);
  if (!args.has_value()) {
    std::move(call.done).Run(AgentTextResult(args.error(), true));
    return;
  }
  const AgentSnapshotArgs asked = *args;
  if (AgentRefPlaceOf(asked.ref).frame) {
    std::move(call.done).Run(AgentTextResult("Narrow a frame with query or role, not with a ref in it", true));
    return;
  }
  Look(page, asked,
       base::BindOnce(
           [](Call call, AgentSnapshotArgs args, std::string error, std::vector<AgentFrame> frames) {
             CluAgentController& self = CluAgentController::Get();
             CluAgentPage* page = self.PageOf(call.tab_id);
             if (!page || !self.MayStillAnswer(call.session, call.tab_id, call.space_id)) {
               std::move(call.done).Run(AgentTextResult("Stopped by the user", true));
               return;
             }
             if (!error.empty()) {
               std::move(call.done).Run(AgentTextResult(error, true));
               return;
             }
             const AgentTabFacts& facts = page->facts();
             CluAgentSessions::Get().Log(call.session, "snapshot", call.tab_id, "read");
             std::string text = base::StrCat({AgentTabLine(page->web_contents()), "\n",
                                              AgentSnapshotAnswer(facts.lines, facts.shown, facts.cut, args)});
             if (const std::string more = AgentFramesSnapshot(frames, args); !more.empty()) {
               base::StrAppend(&text, {text.ends_with('\n') ? "" : "\n", more});
             }
             self.AddNote(call, *page, text);
             std::move(call.done).Run(AgentTextResult(text));
           },
           std::move(call), asked));
}

void CluAgentController::AddNote(const Call& call, CluAgentPage& page, std::string& text) {
  const std::string site = AgentNoteSite(page.web_contents()->GetLastCommittedURL());
  Profile* profile = Profile::FromBrowserContext(page.web_contents()->GetBrowserContext());
  if (site.empty() || noted_[call.session].contains(site)) {
    return;
  }
  // Once per site and session: it is in what the agent has read already.
  noted_[call.session].insert(site);
  const std::string note = AgentNoteText(profile->GetPrefs()->GetDict(kAgentNotesPref), site);
  if (!note.empty()) {
    base::StrAppend(&text, {text.ends_with('\n') ? "" : "\n", note});
  }
}

void CluAgentController::Read(Call call, CluAgentPage& page) {
  base::expected<AgentReadArgs, std::string> parsed = ParseAgentReadArgs(call.args);
  if (!parsed.has_value()) {
    std::move(call.done).Run(AgentTextResult(parsed.error(), true));
    return;
  }
  const AgentReadArgs args = *parsed;
  if (args.offset > 0) {
    // Later parts come from the read that gave the first one: the same text, and refs that still mean the same elements.
    // An offset points into the kept text only: a fresh read is other text, so never page into it.
    if (!page.facts().read_text) {
      std::move(call.done).Run(AgentTextResult("The page changed since that read. Read it again from offset 0.", true));
      return;
    }
    CluAgentSessions::Get().Log(call.session, "read", call.tab_id, "read");
    std::move(call.done).Run(AgentTextResult(AgentReadAnswer(AgentTabLine(page.web_contents()), *page.facts().read_text,
                                                             page.facts().read_cut, args)));
    return;
  }
  page.ReadFrames(kAgentReadMaxChars / 5, false,
                  base::BindOnce(
                      [](Call call, AgentReadArgs args, std::optional<std::vector<AgentFrame>> frames) {
                        CluAgentController& self = CluAgentController::Get();
                        CluAgentPage* page = self.PageOf(call.tab_id);
                        if (!frames || !page || !self.MayStillAnswer(call.session, call.tab_id, call.space_id)) {
                          std::move(call.done).Run(AgentTextResult(
                              page && !frames ? "The page changed. Read it again." : "Stopped by the user", true));
                          return;
                        }
                        self.ReadPage(std::move(call), *page, args, std::move(*frames));
                      },
                      std::move(call), args));
}

void CluAgentController::ReadPage(Call call,
                                  CluAgentPage& page,
                                  const AgentReadArgs& args,
                                  std::vector<AgentFrame> frames) {
  std::string gen = NewGen();
  // kReadScript takes kSnapshotScript, so the text and its refs come from one moment of the page.
  std::u16string script =
      base::StrCat({kReadScript, u"(", kSnapshotScript, u",\"", base::UTF8ToUTF16(gen), u"\",",
                    base::NumberToString16(kAgentReadMaxChars), u")"});
  page.Run(std::move(script),
           base::BindOnce(
               [](Call call, std::string gen, AgentReadArgs args, std::vector<AgentFrame> frames, base::Value value) {
                 CluAgentController& self = CluAgentController::Get();
                 CluAgentPage* page = self.PageOf(call.tab_id);
                 if (!page || !self.MayStillAnswer(call.session, call.tab_id, call.space_id)) {
                   std::move(call.done).Run(AgentTextResult("Stopped by the user", true));
                   return;
                 }
                 const std::string* text = value.is_dict() ? value.GetDict().FindString("text") : nullptr;
                 if (!text) {
                   std::move(call.done).Run(AgentTextResult("The page did not answer", true));
                   return;
                 }
                 AgentTabFacts facts = FactsWithFrames(AgentTabFactsFrom(std::move(gen), value.GetDict()), frames);
                 facts.read_text = TruncateAgentText(AgentTextWithFrames(*text, frames), kAgentReadMaxChars * 3);
                 facts.read_cut = value.GetDict().FindBool("cut").value_or(false) ||
                                  std::ranges::any_of(frames, [](const AgentFrame& frame) { return frame.cut; });
                 facts.cut = false;
                 std::string out =
                     AgentReadAnswer(AgentTabLine(page->web_contents()), *facts.read_text, facts.read_cut, args);
                 page->facts() = std::move(facts);
                 CluAgentSessions::Get().Log(call.session, "read", call.tab_id, "read");
                 self.AddNote(call, *page, out);
                 std::move(call.done).Run(AgentTextResult(out));
               },
               std::move(call), gen, args, std::move(frames)));
}

void CluAgentController::Screenshot(Call call, CluAgentPage& page) {
  const std::string* ref = call.args.FindString("ref");
  const bool full = call.args.FindBool("full").value_or(false);
  auto give = [](Call call, bool ok, std::string base64, std::string note) {
    if (!CluAgentController::Get().MayStillAnswer(call.session, call.tab_id, call.space_id)) {
      std::move(call.done).Run(AgentTextResult("Stopped by the user", true));
      return;
    }
    if (!ok || base64.empty() || base64.size() > kMaxScreenshotBytes * 4 / 3) {
      std::move(call.done).Run(AgentTextResult(
          base64.size() > kMaxScreenshotBytes ? "That picture is too big. Take one of a ref." : "No screenshot", true));
      return;
    }
    CluAgentSessions::Get().Log(call.session, "screenshot", call.tab_id, "taken");
    std::move(call.done).Run(ImageResult(std::move(base64), note));
  };
  if (!ref && !full && !page.resized()) {
    // Any tab of the space, in the background or in another window: nothing comes to the front (CaptureAgentPage).
    CaptureAgentPage(page.web_contents(),
                     base::BindOnce(
                         [](decltype(give) give, Call call, std::optional<std::vector<uint8_t>> png) {
                           give(std::move(call), !!png, png ? base::Base64Encode(*png) : std::string(), std::string());
                         },
                         give, std::move(call)));
    return;
  }
  if (page.dialog()) {
    std::move(call.done).Run(AgentTextResult(page.DialogText(), true));
    return;
  }
  if (ref && !IsAgentRef(*ref)) {
    std::move(call.done).Run(AgentTextResult("Give a ref from the last snapshot, like e2", true));
    return;
  }
  const AgentRefPlace place = AgentRefPlaceOf(ref ? *ref : std::string());
  const auto frame_gen = page.facts().frame_gens.find(place.frame);
  if (place.frame && (frame_gen == page.facts().frame_gens.end() || !page.FrameAt(place.frame))) {
    std::move(call.done).Run(AgentTextResult("That frame is gone. Take a new snapshot.", true));
    return;
  }
  ShareWithDialog(call, page);
  if (!ref && !full) {
    // At another size the tab holds only a part of the page, or more than the page.
    base::ScopedClosureRunner painting = HoldAgentPagePainting(page.web_contents());
    page.devtools().Send(
        "Page.captureScreenshot", base::DictValue().Set("format", "png"),
        base::BindOnce(
            [](decltype(give) give, base::ScopedClosureRunner painting, Call call, bool ok, base::DictValue result) {
              std::string* data = result.FindString("data");
              give(std::move(call), ok && data, data ? std::move(*data) : std::string(), std::string());
            },
            give, std::move(painting), std::move(call)));
    return;
  }
  // A box in the page's own pixels, `call.tab_id`'s page still there.
  auto take = [](decltype(give) give, Call call, gfx::RectF box) {
                 CluAgentPage* page = CluAgentController::Get().PageOf(call.tab_id);
                 if (!page) {
                   std::move(call.done).Run(AgentTextResult("That tab closed", true));
                   return;
                 }
                 const double scale = std::min(1.0, kMaxShotHeight / static_cast<double>(box.height()));
                 // The page keeps painting until the picture is there, hidden as it is.
                 base::ScopedClosureRunner painting = HoldAgentPagePainting(page->web_contents());
                 page->devtools().Send(
                     "Page.captureScreenshot",
                     base::DictValue()
                         .Set("format", "png")
                         .Set("captureBeyondViewport", true)
                         .Set("clip", base::DictValue()
                                          .Set("x", static_cast<double>(box.x()))
                                          .Set("y", static_cast<double>(box.y()))
                                          .Set("width", static_cast<double>(box.width()))
                                          .Set("height", static_cast<double>(box.height()))
                                          .Set("scale", scale)),
                     base::BindOnce(
                         [](decltype(give) give, base::ScopedClosureRunner painting, Call call, double scale, bool ok,
                            base::DictValue result) {
                           std::string* data = result.FindString("data");
                           give(std::move(call), ok && data, data ? std::move(*data) : std::string(),
                                scale < 1 ? base::StrCat({"Scaled to ", base::NumberToString(static_cast<int>(scale * 100)),
                                                          "%: the page is long."})
                                          : std::string());
                         },
                         give, std::move(painting), std::move(call), scale));
  };
  std::u16string script = AgentScriptCall(
      kBoxScript, {base::Value(place.ref), base::Value(place.frame ? frame_gen->second : page.facts().gen)});
  const int frame = place.frame;
  page.RunAt(frame, std::move(script),
             base::BindOnce(
                 [](decltype(give) give, decltype(take) take, int frame, Call call, base::Value value) {
                   CluAgentPage* page = CluAgentController::Get().PageOf(call.tab_id);
                   const base::DictValue* found = value.GetIfDict();
                   const base::DictValue* box = found && frame ? found->FindDict("seen") : found;
                   const std::optional<double> x = box ? box->FindDouble("x") : std::nullopt;
                   const std::optional<double> y = box ? box->FindDouble("y") : std::nullopt;
                   const std::optional<double> width = box ? box->FindDouble("width") : std::nullopt;
                   const std::optional<double> height = box ? box->FindDouble("height") : std::nullopt;
                   if (!page || !x || !y || !width || !height || *width < 1 || *height < 1) {
                     std::move(call.done).Run(AgentTextResult(page ? ErrorOf(value) : "That tab closed", true));
                     return;
                   }
                   const gfx::RectF at(*x, *y, *width, *height);
                   if (!frame) {
                     take(give, std::move(call), at);
                     return;
                   }
                   // The frame's script knows its own window alone; the browser knows where that is in the page.
                   page->PlaceInPage(
                       frame, at.CenterPoint(),
                       base::BindOnce(
                           [](decltype(give) give, decltype(take) take, Call call, gfx::RectF at,
                              std::optional<CluAgentPage::Place> place) {
                             if (!place) {
                               std::move(call.done).Run(
                                   AgentTextResult("Something covers that ref. Take a screenshot of the page.", true));
                               return;
                             }
                             at.Offset(place->in_page - at.CenterPoint());
                             take(give, std::move(call), at);
                           },
                           give, take, std::move(call), at));
                 },
                 give, take, frame, std::move(call)));
}

void CluAgentController::Pdf(Call call, CluAgentPage& page) {
  page.devtools().Send(
      "Page.printToPDF", base::DictValue().Set("printBackground", true).Set("preferCSSPageSize", true),
      base::BindOnce(
          [](Call call, bool ok, base::DictValue result) {
            CluAgentController& self = CluAgentController::Get();
            CluAgentPage* page = self.PageOf(call.tab_id);
            if (!page || !self.MayStillAnswer(call.session, call.tab_id, call.space_id)) {
              std::move(call.done).Run(AgentTextResult("Stopped by the user", true));
              return;
            }
            std::string* data = result.FindString("data");
            if (!ok || !data || data->empty() || data->size() > kMaxPdfBytes * 4 / 3) {
              std::move(call.done).Run(AgentTextResult(
                  ok && data && !data->empty() ? "That PDF is too big" : "The page could not be made a PDF", true));
              return;
            }
            CluAgentSessions::Get().Log(call.session, "pdf", call.tab_id, "made");
            std::move(call.done).Run(base::Value(base::DictValue().Set(
                "content",
                base::ListValue().Append(
                    base::DictValue()
                        .Set("type", "resource")
                        .Set("resource", base::DictValue()
                                             .Set("uri", base::StrCat({"rio://page/", call.tab_id, ".pdf"}))
                                             .Set("mimeType", "application/pdf")
                                             .Set("blob", std::move(*data)))))));
          },
          std::move(call)));
}

void CluAgentController::Styles(Call call, CluAgentPage& page) {
  const std::string& ref = *call.args.FindString("ref");
  base::ListValue names;
  if (const base::ListValue* asked = call.args.FindList("names")) {
    for (const base::Value& name : *asked) {
      if (names.size() < 50 && name.GetString().size() <= 100) {
        names.Append(name.GetString());
      }
    }
  }
  if (!IsAgentRef(ref)) {
    std::move(call.done).Run(AgentTextResult("Give a ref from the last snapshot, like e2", true));
    return;
  }
  const AgentRefPlace place = AgentRefPlaceOf(ref);
  auto gen = page.facts().frame_gens.find(place.frame);
  page.RunAt(place.frame,
           AgentScriptCall(kStylesScript,
                           {base::Value(place.ref),
                            base::Value(gen != page.facts().frame_gens.end() ? gen->second : page.facts().gen),
                            base::Value(std::move(names))}),
           base::BindOnce(
               [](Call call, base::Value value) {
                 if (!CluAgentController::Get().MayStillAnswer(call.session, call.tab_id, call.space_id)) {
                   std::move(call.done).Run(AgentTextResult("Stopped by the user", true));
                   return;
                 }
                 const base::ListValue* box = value.is_dict() ? value.GetDict().FindList("box") : nullptr;
                 const base::ListValue* styles = value.is_dict() ? value.GetDict().FindList("styles") : nullptr;
                 if (!box || box->size() != 4 || !styles) {
                   std::move(call.done).Run(AgentTextResult(ErrorOf(value), true));
                   return;
                 }
                 std::string text = "box:";
                 for (const base::Value& side : *box) {
                   base::StrAppend(&text, {" ", base::NumberToString(side.GetIfDouble().value_or(0))});
                 }
                 text += " (x y width height, CSS pixels of the page)\n";
                 for (const base::Value& style : *styles) {
                   const base::ListValue* pair = style.GetIfList();
                   if (pair && pair->size() == 2 && (*pair)[0].is_string() && (*pair)[1].is_string()) {
                     base::StrAppend(&text, {(*pair)[0].GetString(), ": ", (*pair)[1].GetString(), "\n"});
                   }
                 }
                 CluAgentSessions::Get().Log(call.session, "styles", call.tab_id, "read");
                 std::move(call.done).Run(AgentTextResult(text));
               },
               std::move(call)));
}

void CluAgentController::Emulate(Call call, CluAgentPage& page) {
  const base::expected<AgentView, std::string> view = ParseAgentView(call.args);
  if (!view.has_value()) {
    std::move(call.done).Run(AgentTextResult(view.error(), true));
    return;
  }
  // They end with Rio's DevTools client on the page, so with this session's hold of the tab.
  CluAgentDevTools& devtools = page.devtools();
  auto media = [](std::string_view scheme) {
    base::ListValue features;
    if (!scheme.empty()) {
      features.Append(base::DictValue().Set("name", "prefers-color-scheme").Set("value", scheme));
    }
    return base::DictValue().Set("features", std::move(features));
  };
  if (view->reset) {
    devtools.Send("Emulation.clearDeviceMetricsOverride", base::DictValue(), base::DoNothing());
    if (view->scheme.empty()) {
      devtools.Send("Emulation.setEmulatedMedia", media(std::string_view()), base::DoNothing());
    }
    page.set_resized(false);
  }
  if (!view->scheme.empty()) {
    devtools.Send("Emulation.setEmulatedMedia", media(view->scheme), base::DoNothing());
  }
  if (view->width) {
    // A height or a scale of 0 keeps the tab's own.
    devtools.Send("Emulation.setDeviceMetricsOverride",
                  base::DictValue()
                      .Set("width", view->width)
                      .Set("height", view->height)
                      .Set("deviceScaleFactor", 0)
                      .Set("mobile", view->phone),
                  base::DoNothing());
    page.set_resized(true);
  }
  CluAgentSessions::Get().Log(call.session, "emulate", call.tab_id, AgentViewText(*view));
  // The commands answer in order. This one says what the page itself has now.
  devtools.Send(
      "Page.getLayoutMetrics", base::DictValue(),
      base::BindOnce(
          [](Call call, std::string said, bool ok, base::DictValue result) {
            if (!CluAgentController::Get().MayStillAnswer(call.session, call.tab_id, call.space_id)) {
              std::move(call.done).Run(AgentTextResult("Stopped by the user", true));
              return;
            }
            const std::optional<int> width = result.FindIntByDottedPath("cssLayoutViewport.clientWidth");
            const std::optional<int> height = result.FindIntByDottedPath("cssLayoutViewport.clientHeight");
            if (!ok || !width || !height) {
              std::move(call.done).Run(AgentTextResult("The page did not answer", true));
              return;
            }
            std::move(call.done).Run(AgentTextResult(
                base::StrCat({said, " The page is ", base::NumberToString(*width), " by ", base::NumberToString(*height),
                              " CSS pixels now. It stays so until you reset it or this session ends."})));
          },
          std::move(call), AgentViewText(*view)));
}

// ---- going places ----------------------------------------------------------------------------------------------------

void CluAgentController::AnswerLoaded(Call call, std::string said, base::TimeTicks until) {
  Later(base::BindOnce(
            [](Call call, std::string said, base::TimeTicks until) {
              CluAgentController& self = CluAgentController::Get();
              CluAgentPage* page = self.PageOf(call.tab_id);
              if (!page || !self.MayStillAnswer(call.session, call.tab_id, call.space_id)) {
                std::move(call.done).Run(AgentTextResult(
                    page ? "Stopped by the user"
                         : "That tab closed. An address that is a download opens no page: use download on another tab.",
                    true));
                return;
              }
              if (CluAgentSessions::Get().PauseWaiting(call.tab_id)) {
                std::move(call.done).Run(AgentTextResult(base::StrCat({"That address is a download. ", kAsksDownload})));
                return;
              }
              content::WebContents* contents = page->web_contents();
              const bool loading = IsLoading(contents);
              if (loading && base::TimeTicks::Now() < until) {
                self.AnswerLoaded(std::move(call), std::move(said), until);
                return;
              }
              if (const std::string refused = page->TakeRefused(); !refused.empty()) {
                std::move(call.done).Run(AgentTextResult(refused, true));
                return;
              }
              const bool broken = !loading && IsErrorPage(contents);
              std::move(call.done)
                  .Run(AgentTextResult(
                      base::StrCat({said, " ", AgentTabLine(contents),
                                    loading  ? "\nStill loading. wait waits for it."
                                    : broken ? "\nThe page could not be loaded: Rio shows an error page."
                                             : ""}),
                      broken));
            },
            std::move(call), std::move(said), until),
        kPoll);
}

void CluAgentController::Go(Call call, CluAgentPage& page) {
  content::NavigationController& controller = page.web_contents()->GetController();
  CluAgentSessions& sessions = CluAgentSessions::Get();
  std::string said;
  if (call.tool == "navigate") {
    const std::string& raw = *call.args.FindString("url");
    const GURL url(raw);
    if (raw.size() > 8192 || !url.is_valid() || !url.SchemeIsHTTPOrHTTPS()) {
      std::move(call.done).Run(AgentTextResult("Rio opens only http and https URLs", true));
      return;
    }
    sessions.Log(call.session, call.tool, url.spec(), "loading");
    content::NavigationController::LoadURLParams params(url);
    params.transition_type = ui::PAGE_TRANSITION_AUTO_BOOKMARK;
    page.NoteAct();
    controller.LoadURLWithParams(params);
    said = "Now at";
  } else if (call.tool == "back" || call.tool == "forward") {
    const bool back = call.tool == "back";
    if (!(back ? controller.CanGoBack() : controller.CanGoForward())) {
      std::move(call.done).Run(AgentTextResult(back ? "There is no page to go back to" : "There is no page to go forward to", true));
      return;
    }
    sessions.Log(call.session, call.tool, call.tab_id, "loading");
    page.NoteAct();
    if (back) {
      controller.GoBack();
    } else {
      controller.GoForward();
    }
    said = back ? "Back at" : "Forward at";
  } else {
    content::NavigationEntry* entry = controller.GetLastCommittedEntry();
    if (entry && entry->GetHasPostData()) {
      // Sending a form twice can buy twice.
      sessions.Log(call.session, call.tool, call.tab_id, "refused: it would send a form again");
      std::move(call.done).Run(AgentTextResult("That page came from sending a form, and loading it again would send it again. "
                                               "Ask the user, or navigate to the address.",
                                               true));
      return;
    }
    sessions.Log(call.session, call.tool, call.tab_id, "loading");
    page.NoteAct();
    controller.Reload(content::ReloadType::NORMAL, /*check_for_repost=*/true);
    said = "Loaded again";
  }
  AnswerLoaded(std::move(call), std::move(said), base::TimeTicks::Now() + kLoadWait);
}

void CluAgentController::Wait(Call call, CluAgentPage& page) {
  const std::string* element = call.args.FindString("element");
  if (element && !IsAgentSelector(*element)) {
    std::move(call.done).Run(AgentTextResult(
        "element is a CSS selector of tags, ids, classes and [role], [type], [name], [data-testid] or [aria-label]", true));
    return;
  }
  const int seconds = std::clamp(static_cast<int>(call.args.FindDouble("timeout").value_or(10)), 1, 60);
  WaitUntil(std::move(call), base::TimeTicks::Now() + base::Seconds(seconds));
}

void CluAgentController::WaitUntil(Call call, base::TimeTicks until) {
  CluAgentPage* page = PageOf(call.tab_id);
  if (!page || !MayStillAnswer(call.session, call.tab_id, call.space_id)) {
    std::move(call.done).Run(AgentTextResult(page ? "Stopped by the user" : "That tab closed", true));
    return;
  }
  const std::string* text = call.args.FindString("text");
  const std::string* element = call.args.FindString("element");
  auto finish = [](Call call, base::TimeTicks until, base::Value value) {
    CluAgentController& self = CluAgentController::Get();
    CluAgentPage* page = self.PageOf(call.tab_id);
    if (!page || !self.MayStillAnswer(call.session, call.tab_id, call.space_id)) {
      std::move(call.done).Run(AgentTextResult(page ? "Stopped by the user" : "That tab closed", true));
      return;
    }
    content::WebContents* contents = page->web_contents();
    const base::DictValue* found = value.GetIfDict();
    if (found && found->FindString("error")) {
      std::move(call.done).Run(AgentTextResult(ErrorOf(value), true));
      return;
    }
    const std::string* url = call.args.FindString("url");
    const std::string* title = call.args.FindString("title");
    const std::string* text = call.args.FindString("text");
    const std::string* element = call.args.FindString("element");
    const bool gone = call.args.FindBool("gone").value_or(false);
    std::vector<std::string_view> missing;
    if (url && !Holds(base::UTF8ToUTF16(contents->GetLastCommittedURL().possibly_invalid_spec()), *url)) {
      missing.push_back("url");
    }
    if (title && !Holds(contents->GetTitle(), *title)) {
      missing.push_back("title");
    }
    // A page that didn't answer this time shows neither.
    if (text && (!found || found->FindBool("text").value_or(false) == gone)) {
      missing.push_back("text");
    }
    if (element && (!found || found->FindBool("element").value_or(false) == gone)) {
      missing.push_back("element");
    }
    if (!url && !title && !text && !element && IsLoading(contents)) {
      missing.push_back("the page to load");
    }
    if (missing.empty()) {
      CluAgentSessions::Get().Log(call.session, "wait", call.tab_id, "done");
      std::move(call.done).Run(AgentTextResult(base::StrCat({"Yes. ", AgentTabLine(contents)})));
      return;
    }
    if (base::TimeTicks::Now() >= until) {
      std::string names;
      for (std::string_view name : missing) {
        base::StrAppend(&names, {names.empty() ? "" : ", ", name});
      }
      CluAgentSessions::Get().Log(call.session, "wait", call.tab_id, "timed out");
      std::move(call.done).Run(
          AgentTextResult(base::StrCat({"Not yet: ", names, ". ", AgentTabLine(contents)}), true));
      return;
    }
    Later(base::BindOnce(&CluAgentController::WaitUntil, base::Unretained(&self), std::move(call), until), kPoll);
  };
  if (!text && !element) {
    finish(std::move(call), until, base::Value());
    return;
  }
  std::u16string script =
      AgentScriptCall(kWaitScript, {base::Value(text ? TruncateAgentText(*text, 1000) : std::string()),
                                    base::Value(element ? *element : std::string())});
  page->Run(std::move(script), base::BindOnce(finish, std::move(call), until));
}

// ---- acting ----------------------------------------------------------------------------------------------------------

void CluAgentController::Check(Step step, CluAgentPage& page) {
  if (step.action.ref.empty() && page.facts().gen.empty()) {
    // Scrolling the page needs no ref, but the page is checked all the same.
    Look(page, AgentSnapshotArgs(),
         base::BindOnce(
             [](Step step, std::string error, std::vector<AgentFrame>) {
               CluAgentController& self = CluAgentController::Get();
               CluAgentPage* page = self.PageOf(step.tab_id);
               if (!error.empty() || !page || !self.MayStillAnswer(step.session, step.tab_id, step.space_id)) {
                 std::move(step.done).Run(AgentTextResult(error.empty() ? "Stopped by the user" : error, true));
                 return;
               }
               self.Check(std::move(step), *page);
             },
             std::move(step)));
    return;
  }
  // The page and the ref itself: a Buy Now button on a product page pauses even though its URL has no checkout word, and
  // Enter in a field of a checkout or sign-in form pauses as clicking its submit button would. Only refs of the page's
  // last snapshot: its facts went with any navigation since.
  const AgentTabFacts& facts = page.facts();
  const AgentTargetFacts* target = step.action.ref.empty() ? nullptr : facts.Target(step.action.ref);
  const AgentTargetFacts* to = step.action.to.empty() ? nullptr : facts.Target(step.action.to);
  if ((!target && !step.action.ref.empty()) || (!to && !step.action.to.empty())) {
    std::move(step.done).Run(
        AgentTextResult("That ref is not in the last snapshot of this page. Take a new snapshot.", true));
    return;
  }
  step.gen = facts.gen;
  step.frame = AgentRefPlaceOf(step.action.ref).frame;
  if (step.frame) {
    auto gen = facts.frame_gens.find(step.frame);
    if (gen == facts.frame_gens.end() || !page.FrameAt(step.frame)) {
      std::move(step.done).Run(AgentTextResult("That frame is gone. Take a new snapshot.", true));
      return;
    }
    step.frame_gen = gen->second;
  }
  step.reason = PauseOf(page, facts.page, step, target, to);
  if (step.reason == AgentPause::kNone) {
    Act(std::move(step), true);
    return;
  }
  PinThenPause(std::move(step));
}

// static
AgentPause CluAgentController::PauseOf(const CluAgentPage& page,
                                       const AgentPageFacts& facts,
                                       const Step& step,
                                       const AgentTargetFacts* target,
                                       const AgentTargetFacts* to) {
  const AgentPause by_page =
      ClassifyAgentStep(page.web_contents()->GetLastCommittedURL(), facts, step.action, target, to);
  content::RenderFrameHost* frame = step.frame ? page.FrameAt(step.frame) : nullptr;
  if (!frame || (by_page != AgentPause::kNone && by_page != AgentPause::kUpload)) {
    return by_page;
  }
  return ClassifyAgentStep(frame->GetLastCommittedURL(), facts, step.action, target, to);
}

void CluAgentController::PinThenPause(Step step) {
  CluAgentPage* page = PageOf(step.tab_id);
  if (!page) {
    std::move(step.done).Run(AgentTextResult("That tab closed", true));
    return;
  }
  // Pins the element the check saw before the card shows; Continue acts on it alone.
  step.pin = base::Uuid::GenerateRandomV4().AsLowercaseString();
  step.covered = false;
  std::u16string script = AgentScriptCall(
      kPinScript, {base::Value(AgentRefPlaceOf(step.action.ref).ref), base::Value(step.frame ? step.frame_gen : step.gen),
                   base::Value(step.pin), base::Value(AgentRefPlaceOf(step.action.to).ref)});
  const int frame = step.frame;
  page->RunAt(
      frame, std::move(script),
      base::BindOnce(
          [](Step step, base::Value value) {
            CluAgentController& self = CluAgentController::Get();
            CluAgentPage* page = self.PageOf(step.tab_id);
            const base::DictValue* result = value.GetIfDict();
            if (!page || !result || !result->FindBool("ok").value_or(false)) {
              std::move(step.done).Run(AgentTextResult(page ? ErrorOf(value) : "That tab closed", true));
              return;
            }
            const base::ListValue* list = result->FindList("facts");
            const base::ListValue* to_list = result->FindList("toFacts");
            const std::optional<AgentTargetFacts> live = list ? AgentTargetFactsFrom(*list) : std::nullopt;
            const std::optional<AgentTargetFacts> to = to_list ? AgentTargetFactsFrom(*to_list) : std::nullopt;
            if (!live || (!step.action.to.empty() && !to) || page->facts().gen != step.gen) {
              std::move(step.done).Run(AgentTextResult("The page changed. Take a new snapshot.", true));
              return;
            }
            // The element as it is now decides the pause and names it on the card. An action that paused for its page or
            // its snapshot's facts still waits; one that pauses for neither now is refused, so a page that keeps
            // changing never acts without a fresh snapshot.
            content::RenderFrameHost* frame = step.frame ? page->FrameAt(step.frame) : nullptr;
            const GURL& url = frame ? frame->GetLastCommittedURL() : page->web_contents()->GetLastCommittedURL();
            const AgentTargetFacts* target = step.action.ref.empty() ? nullptr : &*live;
            const AgentPause now = PauseOf(*page, page->facts().page, step, target, to ? &*to : nullptr);
            if (now != AgentPause::kNone) {
              step.reason = now;
            }
            if (step.reason == AgentPause::kNone) {
              CluAgentSessions::Get().Log(step.session, step.action.tool, step.action.ref, "refused: the page changed");
              std::move(step.done).Run(AgentTextResult("The page changed. Take a new snapshot.", true));
              return;
            }
            const std::string card = AgentActionText(step.action, target, to ? &*to : nullptr, url);
            const std::string session = step.session;
            const std::string tab_id = step.tab_id;
            const std::string tool = step.action.tool;
            const std::string pin = step.pin;
            const AgentPause reason = step.reason;
            CluAgentSessions::Get().Pause(
                session, tab_id, reason, tool, card,
                base::BindOnce(&CluAgentController::Act, base::Unretained(&self), std::move(step)), pin);
          },
          std::move(step)));
}

void CluAgentController::Act(Step step, bool allowed) {
  CluAgentPage* page = PageOf(step.tab_id);
  if (!allowed || !page || !MayStillAnswer(step.session, step.tab_id, step.space_id)) {
    CluAgentSessions::Get().Log(step.session, step.action.tool, step.action.ref, "stopped");
    std::move(step.done).Run(AgentTextResult("Stopped by the user", true));
    return;
  }
  if (page->dialog()) {
    std::move(step.done).Run(AgentTextResult(page->DialogText(), true));
    return;
  }
  if (step.frame && !std::exchange(step.covered, false)) {
    Cover(std::move(step), *page);
    return;
  }
  const AgentAction& action = step.action;
  // The code of the key press sends: its keyup ends the act script's guard wherever focus moved.
  const std::optional<AgentKeyStroke> stroke =
      action.tool == "press" ? AgentKeyStrokeFor(action.text) : std::nullopt;
  const bool typing = action.tool == "type";
  const bool acts_in_page = action.tool == "fill" || action.tool == "select" || action.tool == "scroll";
  std::u16string script = AgentScriptCall(
      kActScript,
      {base::Value(AgentRefPlaceOf(action.ref).ref), base::Value(action.tool == "upload" ? "click" : action.tool),
       base::Value(acts_in_page ? action.text : std::string()), base::Value(step.frame ? step.frame_gen : step.gen),
       base::Value(step.pin),
       base::Value(stroke ? stroke->code : std::string()),
       base::Value(base::DictValue()
                       .Set("to", AgentRefPlaceOf(action.to).ref)
                       .Set("page", AgentPageFactsValue(page->facts().page))
                       .Set("button", action.button)
                       .Set("count", typing ? std::max(1, AgentTextKeys(action.text)) : action.count)
                       .Set("amount", action.amount)
                       .Set("clear", action.clear)
                       .Set("dx", action.dx)
                       .Set("dy", action.dy))});
  const int document = page->document();
  const int frame = step.frame;
  page->RunAt(frame, std::move(script),
              base::BindOnce(&CluAgentController::OnActed, base::Unretained(this), std::move(step), document));
}

void CluAgentController::Cover(Step step, CluAgentPage& page) {
  const std::string& tool = step.action.tool;
  const bool acts_in_page = tool == "fill" || tool == "select" || tool == "scroll" || tool == "hover";
  const int keys = tool == "type" ? AgentTextKeys(step.action.text) : 0;
  const int ms = acts_in_page ? 0 : tool == "drag" ? 5000 : 1500 + 20 * keys;
  std::u16string script = AgentScriptCall(
      kActScript, {base::Value(""), base::Value("cover"), base::Value(""), base::Value(step.gen), base::Value(""),
                   base::Value(""), base::Value(base::DictValue().Set("ms", ms))});
  page.Run(std::move(script),
           base::BindOnce(
               [](Step step, base::Value value) {
                 CluAgentController& self = CluAgentController::Get();
                 CluAgentPage* page = self.PageOf(step.tab_id);
                 if (!page || !self.MayStillAnswer(step.session, step.tab_id, step.space_id)) {
                   std::move(step.done).Run(AgentTextResult("Stopped by the user", true));
                   return;
                 }
                 const base::DictValue* result = value.GetIfDict();
                 const base::DictValue* live = result ? result->FindDict("page") : nullptr;
                 if (!live || page->facts().gen != step.gen) {
                   std::move(step.done).Run(AgentTextResult("The page changed. Take a new snapshot.", true));
                   return;
                 }
                 // A password field or a payment frame the page grew since the snapshot counts for its frames too.
                 AddAgentFrameFacts(page->facts().page, AgentPageFactsFrom(*live));
                 const AgentTargetFacts* target = page->facts().Target(step.action.ref);
                 if ((step.reason == AgentPause::kNone || step.reason == AgentPause::kUpload) &&
                     PauseOf(*page, page->facts().page, step, target, page->facts().Target(step.action.to)) !=
                         step.reason) {
                   self.PinThenPause(std::move(step));
                   return;
                 }
                 step.covered = true;
                 self.Act(std::move(step), true);
               },
               std::move(step)));
}

void CluAgentController::OnActed(Step step, int document, base::Value value) {
  CluAgentSessions& sessions = CluAgentSessions::Get();
  const std::string tool = step.action.tool;
  const std::string ref = step.action.ref;
  CluAgentPage* page = PageOf(step.tab_id);
  // Stop, the switch going off, the space closing to agents or another session taking the tab while the script ran: no
  // input.
  if (!page || !MayStillAnswer(step.session, step.tab_id, step.space_id)) {
    sessions.Log(step.session, tool, ref, "stopped");
    std::move(step.done).Run(AgentTextResult("Stopped by the user", true));
    return;
  }
  const base::DictValue* result = value.GetIfDict();
  const bool ok = result && result->FindBool("ok").value_or(false);
  if (!ok && result && result->FindBool("changed").value_or(false)) {
    // The element's name, form, action or default button changed since the check (the card, or the snapshot), or the page
    // grew a field or a frame: nothing was done, and it is checked again as it is now, with a new card if it pauses.
    const base::DictValue* now = result->FindDict("page");
    if (now && page->facts().gen == step.gen) {
      if (step.frame) {
        AddAgentFrameFacts(page->facts().frames, AgentPageFactsFrom(*now));
      } else {
        page->facts().page = AgentPageFactsFrom(*now);
      }
      AddAgentFrameFacts(page->facts().page, page->facts().frames);
      if (!step.again && PauseOf(*page, page->facts().page, step, page->facts().Target(ref),
                                 page->facts().Target(step.action.to)) == AgentPause::kNone) {
        step.again = true;
        Act(std::move(step), true);
        return;
      }
    }
    sessions.Log(step.session, tool, ref, "refused: the page changed");
    PinThenPause(std::move(step));
    return;
  }
  if (!ok) {
    sessions.Log(step.session, tool, ref, "failed");
    std::move(step.done).Run(AgentTextResult(ErrorOf(value), true));
    return;
  }
  if (tool == "fill" || tool == "select" || tool == "scroll") {
    sessions.Log(step.session, tool, ref, "done");
    page->NoteInput();
    std::string said = "Done.";
    if (tool == "scroll") {
      const int of = static_cast<int>(result->FindDouble("of").value_or(0));
      said = of > 0 ? base::StrCat({"Scrolled to ", base::NumberToString(static_cast<int>(result->FindDouble("at").value_or(0))),
                                    " of ", base::NumberToString(of), " pixels."})
                    : std::string("Nothing there scrolls.");
    }
    Finish(std::move(step), *page, std::move(said));
    return;
  }
  // Another document came in while the script ran (a navigation committed, a back/forward cache restore): the input
  // would land on a page nobody checked.
  const std::optional<double> x = result->FindDouble("x");
  const std::optional<double> y = result->FindDouble("y");
  if (page->document() != document) {
    sessions.Log(step.session, tool, ref, "refused: the page changed");
    std::move(step.done).Run(AgentTextResult("The page changed. Nothing was done.", true));
    return;
  }
  // The page as it is now, with the elements' checked facts: a payment frame or a password field added since the
  // snapshot pauses an action that did not, with a card, before any input, and so does what a drag by a distance lands
  // on. An action the user allowed acts as shown; an upload they allowed as an upload alone waits again if the page has
  // turned into a checkout.
  if (step.reason == AgentPause::kNone || step.reason == AgentPause::kUpload) {
    const base::DictValue* live_page = result->FindDict("page");
    const base::ListValue* list = result->FindList("facts");
    const base::ListValue* to_list = result->FindList("toFacts");
    const std::optional<AgentTargetFacts> target = list ? AgentTargetFactsFrom(*list) : std::nullopt;
    const std::optional<AgentTargetFacts> to = to_list ? AgentTargetFactsFrom(*to_list) : std::nullopt;
    if (!live_page || !target || (to_list && !to) || page->facts().gen != step.gen) {
      sessions.Log(step.session, tool, ref, "refused: the page changed");
      std::move(step.done).Run(AgentTextResult("The page changed. Take a new snapshot.", true));
      return;
    }
    AgentPageFacts now = AgentPageFactsFrom(*live_page);
    // The page around a frame was looked at a moment ago (Cover).
    AddAgentFrameFacts(now, step.frame ? page->facts().page : page->facts().frames);
    const AgentPause pause = PauseOf(*page, now, step, &*target, to ? &*to : nullptr);
    if (pause != step.reason) {
      page->facts().page = std::move(now);
      sessions.Log(step.session, tool, ref, "refused: the page changed");
      const GURL& url = page->web_contents()->GetLastCommittedURL();
      content::RenderFrameHost* in = step.frame ? page->FrameAt(step.frame) : nullptr;
      if (step.action.to.empty() && to &&
          (ClassifyAgentAction(url, page->facts().page, &*to) != AgentPause::kNone ||
           (in && ClassifyAgentAction(in->GetLastCommittedURL(), page->facts().page, &*to) != AgentPause::kNone))) {
        // A distance names nothing the card could show.
        std::move(step.done).Run(AgentTextResult(
            "That drag ends on a control the user must allow. Drag to its ref instead of a distance.", true));
        return;
      }
      step.pin.clear();
      PinThenPause(std::move(step));
      return;
    }
  }
  if ((tool == "click" || tool == "hover" || tool == "drag" || tool == "upload") && (!x || !y)) {
    sessions.Log(step.session, tool, ref, "failed");
    std::move(step.done).Run(AgentTextResult("The page did not answer", true));
    return;
  }
  const gfx::PointF at = x && y ? gfx::PointF(*x, *y) : gfx::PointF();
  if (tool == "drag") {
    const gfx::PointF to(result->FindDouble("toX").value_or(*x), result->FindDouble("toY").value_or(*y));
    if (!step.frame) {
      Drag(std::move(step), *page, at, to);
      return;
    }
    // Where it drops first: neither end may meet anything of the page's.
    Place(std::move(step), *page, to, document,
          base::BindOnce(
              [](gfx::PointF at, int document, Step step, CluAgentPage& page, gfx::PointF to) {
                CluAgentController::Get().Place(
                    std::move(step), page, at, document,
                    base::BindOnce(
                        [](gfx::PointF to, Step step, CluAgentPage& page, gfx::PointF at) {
                          CluAgentController::Get().Drag(std::move(step), page, at, to);
                        },
                        to));
              },
              at, document));
    return;
  }
  if (!step.frame || !x || !y) {
    SendInput(std::move(step), *page, at);
    return;
  }
  Place(std::move(step), *page, at, document, base::BindOnce([](Step step, CluAgentPage& page, gfx::PointF at) {
          CluAgentController::Get().SendInput(std::move(step), page, at);
        }));
}

void CluAgentController::Place(Step step, CluAgentPage& page, gfx::PointF at, int document, Placed next) {
  const int frame = step.frame;
  page.PlaceInPage(
      frame, at,
      base::BindOnce(
          [](Step step, int document, Placed next, std::optional<CluAgentPage::Place> place) {
            CluAgentController& self = CluAgentController::Get();
            CluAgentPage* page = self.PageOf(step.tab_id);
            if (!page || !self.MayStillAnswer(step.session, step.tab_id, step.space_id)) {
              std::move(step.done).Run(AgentTextResult("Stopped by the user", true));
              return;
            }
            if (!place || page->document() != document || !page->FrameAt(step.frame)) {
              CluAgentSessions::Get().Log(step.session, step.action.tool, step.action.ref, "failed");
              std::move(step.done).Run(AgentTextResult("Something covers that ref. Take a new snapshot.", true));
              return;
            }
            std::move(next).Run(std::move(step), *page, place->in_view);
          },
          std::move(step), document, std::move(next)));
}

void CluAgentController::Drag(Step step, CluAgentPage& page, gfx::PointF from, gfx::PointF to) {
  page.NoteInput();
  CluAgentSessions::Get().Log(step.session, step.action.tool, step.action.ref, "done");
  SendAgentDrag(page.devtools(), from, to,
                base::BindOnce(
                    [](Step step, bool ok) {
                      CluAgentController& self = CluAgentController::Get();
                      CluAgentPage* page = self.PageOf(step.tab_id);
                      if (!ok || !page) {
                        std::move(step.done).Run(AgentTextResult("The drag did not finish", true));
                        return;
                      }
                      self.Finish(std::move(step), *page, "Done.");
                    },
                    std::move(step)));
}

void CluAgentController::SendInput(Step step, CluAgentPage& page, gfx::PointF at) {
  const std::string& tool = step.action.tool;
  content::WebContents* contents = page.web_contents();
  if (tool == "upload") {
    GiveFiles(std::move(step), page, at);
    return;
  }
  page.NoteInput();
  CluAgentSessions::Get().Log(step.session, tool, step.action.ref, "done");
  if (tool == "click" || tool == "hover") {
    SendAgentMouse(contents, at, step.action.button, tool == "hover" ? 0 : step.action.count, step.action.modifiers);
  } else if (tool == "press") {
    if (std::optional<AgentKeyStroke> stroke = AgentKeyStrokeFor(step.action.text)) {
      SendAgentKey(contents, *stroke);
    }
  } else if (tool == "type") {
    if (step.action.text.empty()) {
      // Everything there is selected: deleting it is what is left to do.
      SendAgentKey(contents, *AgentKeyStrokeFor("Backspace"));
    } else {
      SendAgentText(contents, step.action.text);
    }
  }
  Finish(std::move(step), page, "Done.");
}

void CluAgentController::GiveFiles(Step step, CluAgentPage& page, gfx::PointF at) {
  // The click opens the page's own picker, which Rio answers with the allowed files: no picker shows.
  page.devtools().Send(
      "Page.setInterceptFileChooserDialog", base::DictValue().Set("enabled", true),
      base::BindOnce(
          [](Step step, gfx::PointF at, bool ok, base::DictValue result) {
            CluAgentController& self = CluAgentController::Get();
            CluAgentPage* page = self.PageOf(step.tab_id);
            if (!ok || !page || !self.MayStillAnswer(step.session, step.tab_id, step.space_id)) {
              std::move(step.done).Run(AgentTextResult(ok ? "Stopped by the user" : "The page did not answer", true));
              return;
            }
            page->OnFileChooser(base::BindOnce(
                [](Step step, std::optional<CluAgentPage::FileChooser> chooser) {
                  CluAgentController& self = CluAgentController::Get();
                  CluAgentSessions& sessions = CluAgentSessions::Get();
                  CluAgentPage* page = self.PageOf(step.tab_id);
                  if (page) {
                    page->devtools().Send("Page.setInterceptFileChooserDialog", base::DictValue().Set("enabled", false),
                                          base::DoNothing());
                  }
                  const bool too_many = chooser && !chooser->multiple && step.action.files.size() > 1;
                  if (!page || !chooser || too_many || !self.MayStillAnswer(step.session, step.tab_id, step.space_id)) {
                    sessions.Log(step.session, "upload", step.action.ref, "failed");
                    std::move(step.done).Run(AgentTextResult(
                        too_many ? "That field takes one file" : "The page asked for no file there. Nothing was given.", true));
                    return;
                  }
                  base::ListValue files;
                  for (const std::string& file : step.action.files) {
                    files.Append(file);
                  }
                  page->devtools().Send(
                      "DOM.setFileInputFiles",
                      base::DictValue().Set("files", std::move(files)).Set("backendNodeId", chooser->backend_node_id),
                      base::BindOnce(
                          [](Step step, bool ok, base::DictValue result) {
                            CluAgentController& self = CluAgentController::Get();
                            CluAgentPage* page = self.PageOf(step.tab_id);
                            CluAgentSessions::Get().Log(step.session, "upload", AgentFilesText(step.action.files),
                                                        ok ? "given" : "failed");
                            if (!ok || !page) {
                              std::move(step.done).Run(AgentTextResult("The page did not take the files", true));
                              return;
                            }
                            self.Finish(std::move(step), *page, "Given.");
                          },
                          std::move(step)));
                },
                std::move(step)));
            page->NoteInput();
            SendAgentMouse(page->web_contents(), at, "", 1, 0);
          },
          std::move(step), at));
}

void CluAgentController::Finish(Step step, CluAgentPage& page, std::string text) {
  // What the page looked like before the action: the last snapshot's lines, and where it was.
  Settled before;
  before.lines = page.facts().AllLines();
  before.document = page.document();
  before.url = page.web_contents()->GetLastCommittedURL();
  before.until = base::TimeTicks::Now() + kSettleLoading;
  Later(base::BindOnce(&CluAgentController::Settle, base::Unretained(this), std::move(step), std::move(before),
                       std::move(text)),
        kSettle);
}

void CluAgentController::Settle(Step step, Settled before, std::string text) {
  CluAgentPage* page = PageOf(step.tab_id);
  if (!page || !MayStillAnswer(step.session, step.tab_id, step.space_id)) {
    // It was done; what the page shows now is no longer the agent's to know.
    std::move(step.done).Run(AgentTextResult(page ? text : text + " The tab closed."));
    return;
  }
  if (std::exchange(step.frame, 0)) {
    page->Run(AgentScriptCall(kActScript, {base::Value(""), base::Value("uncover")}), base::DoNothing());
  }
  if (IsLoading(page->web_contents()) && base::TimeTicks::Now() < before.until) {
    Later(base::BindOnce(&CluAgentController::Settle, base::Unretained(this), std::move(step), std::move(before),
                         std::move(text)),
          kPoll);
    return;
  }
  if (CluAgentSessions::Get().PauseWaiting(step.tab_id)) {
    std::move(step.done).Run(AgentTextResult(base::StrCat({text, " It starts a download. ", kAsksDownload})));
    return;
  }
  if (const std::string refused = page->TakeRefused(); !refused.empty()) {
    base::StrAppend(&text, {"\n", refused});
  }
  if (content::WebContents* opened = page->TakeOpened()) {
    base::StrAppend(&text, {"\nThe page opened a new tab behind this one: ", CluTabId::Get(opened), "  ",
                            AgentUrlText(opened->GetVisibleURL())});
  }
  if (page->document() != before.document) {
    std::move(step.done).Run(AgentTextResult(
        base::StrCat({text, "\nAnother page came: ", AgentTabLine(page->web_contents()), "\nTake a snapshot of it."})));
    return;
  }
  if (page->web_contents()->GetLastCommittedURL() != before.url) {
    base::StrAppend(&text, {"\nNow at ", AgentTabLine(page->web_contents())});
  }
  Look(*page, AgentSnapshotArgs(),
       base::BindOnce(
           [](Step step, std::vector<AgentLine> lines, std::string text, std::string error, std::vector<AgentFrame>) {
             CluAgentController& self = CluAgentController::Get();
             CluAgentPage* page = self.PageOf(step.tab_id);
             if (error.empty() && page && self.MayStillAnswer(step.session, step.tab_id, step.space_id)) {
               if (page->facts().blocked > 0) {
                 base::StrAppend(&text, {"\nThe page moved something under it, so Rio held ",
                                         base::NumberToString(page->facts().blocked), " events back. Check what happened."});
               }
               base::StrAppend(&text, {"\n", AgentChanges(lines, page->facts().AllLines())});
             }
             std::move(step.done).Run(AgentTextResult(text));
           },
           std::move(step), std::move(before.lines), std::move(text)));
}

void CluAgentController::AnswerDialog(Call call, CluAgentPage& page) {
  if (!page.dialog()) {
    std::move(call.done).Run(AgentTextResult("The page has no dialog open", true));
    return;
  }
  const CluAgentPage::Dialog dialog = *page.dialog();
  const bool accept = call.args.FindBool("accept").value_or(false);
  const GURL& url = page.web_contents()->GetLastCommittedURL();
  const std::string* message = dialog.type == "beforeunload" ? nullptr : &dialog.message;
  // Leaving a page is no purchase, so its own rule decides; every other accept is read for words that buy.
  const AgentPause reason = dialog.type == "beforeunload"
                                ? (accept ? ClassifyAgentPage(url, page.facts().page) : AgentPause::kNone)
                                : ClassifyAgentDialog(url, page.facts().page, message, accept);
  const std::string card =
      base::StrCat({accept ? "press OK in " : "press Cancel in ", "the page's dialog \"",
                    TruncateAgentText(dialog.type == "beforeunload" ? "Leave this page?" : dialog.message, 200), "\" on ",
                    TruncateAgentText(url.host(), 253)});
  const std::string session = call.session;
  const std::string tab_id = call.tab_id;
  auto run = base::BindOnce(
      [](Call call, int id, bool accept, bool allowed) {
        CluAgentController& self = CluAgentController::Get();
        CluAgentPage* page = self.PageOf(call.tab_id);
        if (!allowed || !page || !self.MayStillAnswer(call.session, call.tab_id, call.space_id)) {
          std::move(call.done).Run(AgentTextResult("Stopped by the user", true));
          return;
        }
        if (!page->dialog() || page->dialog()->id != id) {
          std::move(call.done).Run(AgentTextResult("That dialog is gone", true));
          return;
        }
        base::DictValue params = base::DictValue().Set("accept", accept);
        if (const std::string* text = call.args.FindString("text")) {
          params.Set("promptText", TruncateAgentText(*text, kAgentMaxFillChars));
        }
        page->NoteInput();
        CluAgentSessions::Get().Log(call.session, "dialog", call.tab_id, accept ? "accepted" : "cancelled");
        page->devtools().Send(
            "Page.handleJavaScriptDialog", std::move(params),
            base::BindOnce(
                [](Call call, bool ok, base::DictValue result) {
                  CluAgentController& self = CluAgentController::Get();
                  CluAgentPage* page = self.PageOf(call.tab_id);
                  if (!ok || !page) {
                    std::move(call.done).Run(AgentTextResult(page ? "The dialog did not take the answer" : "That tab closed", true));
                    return;
                  }
                  self.ShareWithDialog(call, *page);
                  Step step;
                  step.session = call.session;
                  step.tab_id = call.tab_id;
                  step.space_id = call.space_id;
                  step.action.tool = "dialog";
                  step.done = std::move(call.done);
                  self.Finish(std::move(step), *page, "Answered.");
                },
                std::move(call)));
      },
      std::move(call), dialog.id, accept);
  CluAgentSessions::Get().Pause(session, tab_id, reason, "dialog", card, std::move(run));
}

// ---- downloads -------------------------------------------------------------------------------------------------------

void CluAgentController::Downloads(Call call, CluAgentPage& page) {
  content::DownloadManager* manager = page.web_contents()->GetBrowserContext()->GetDownloadManager();
  download::SimpleDownloadManager::DownloadVector items;
  manager->GetAllDownloads(&items);
  const std::string* cancel = call.args.FindString("cancel");
  std::string text;
  for (download::DownloadItem* item : items) {
    // Only what this session's own pages started while it held them.
    content::WebContents* from = content::DownloadItemUtils::GetWebContents(item);
    const CluAgentPage* source = nullptr;
    for (const auto& [id, held] : pages_) {
      if (from && held->web_contents() == from && CluAgentSessions::Get().Holds(call.session, id)) {
        source = held.get();
      }
    }
    if (!source || item->GetStartTime() < source->since()) {
      continue;
    }
    if (cancel) {
      if (item->GetGuid() == *cancel) {
        const bool running = item->GetState() == download::DownloadItem::IN_PROGRESS;
        if (running) {
          item->Cancel(/*user_cancel=*/true);
        }
        CluAgentSessions::Get().Log(call.session, "downloads", item->GetFileNameToReportUser().value(), "cancelled");
        std::move(call.done).Run(AgentTextResult(running ? "Cancelled" : "It was over already", !running));
        return;
      }
      continue;
    }
    const int percent = item->PercentComplete();
    std::string state;
    switch (item->GetState()) {
      case download::DownloadItem::IN_PROGRESS:
        state = item->IsDangerous() ? "waiting for the user: Rio warns about it"
                : percent >= 0      ? base::StrCat({base::NumberToString(percent), "%"})
                                    : std::string("downloading");
        break;
      case download::DownloadItem::COMPLETE:
        state = "done";
        break;
      case download::DownloadItem::CANCELLED:
        state = "cancelled";
        break;
      default:
        state = "failed";
        break;
    }
    base::StrAppend(&text, {item->GetGuid(), "  ", TruncateAgentText(item->GetFileNameToReportUser().AsUTF8Unsafe(), 200),
                            "  ", state, "  ", AgentUrlText(item->GetURL(), 200), "\n"});
  }
  if (cancel) {
    std::move(call.done).Run(AgentTextResult("No such download of this session's pages", true));
    return;
  }
  CluAgentSessions::Get().Log(call.session, "downloads", "", "listed");
  std::move(call.done).Run(AgentTextResult(text.empty() ? "This session's pages started no download" : text));
}

void CluAgentController::Download(Call call, CluAgentPage& page) {
  const std::string& raw = *call.args.FindString("url");
  const GURL url(raw);
  if (raw.size() > 8192 || !url.is_valid() || !url.SchemeIsHTTPOrHTTPS()) {
    std::move(call.done).Run(AgentTextResult("Rio downloads only http and https URLs", true));
    return;
  }
  if (page.facts().gen.empty()) {
    // The page is checked as a click on it would be.
    Look(page, AgentSnapshotArgs(),
         base::BindOnce(
             [](Call call, std::string error, std::vector<AgentFrame>) {
               CluAgentController& self = CluAgentController::Get();
               CluAgentPage* page = self.PageOf(call.tab_id);
               if (!error.empty() || !page) {
                 std::move(call.done).Run(AgentTextResult(page ? error : "That tab closed", true));
                 return;
               }
               self.Download(std::move(call), *page);
             },
             std::move(call)));
    return;
  }
  const GURL& at = page.web_contents()->GetLastCommittedURL();
  const AgentPause reason = ClassifyAgentDownload(at, page.facts().page);
  const std::string card = AgentDownloadText(url, std::string_view(), at);
  const std::string session = call.session;
  const std::string tab_id = call.tab_id;
  CluAgentSessions::Get().Pause(
      session, tab_id, reason, "download", card,
      base::BindOnce(
          [](Call call, GURL url, bool allowed) {
            CluAgentController& self = CluAgentController::Get();
            CluAgentPage* page = self.PageOf(call.tab_id);
            if (!allowed || !page || !self.MayStillAnswer(call.session, call.tab_id, call.space_id)) {
              std::move(call.done).Run(AgentTextResult("Stopped by the user", true));
              return;
            }
            StartDownload(page->web_contents(), url, GURL(), std::string());
            CluAgentSessions::Get().Log(call.session, "download", url.spec(), "started");
            std::move(call.done).Run(AgentTextResult("Started. downloads says how far it is."));
          },
          std::move(call), url));
}

void CluAgentController::OnHeldDownload(AgentDownload download) {
  CluAgentSessions& sessions = CluAgentSessions::Get();
  const std::string session = sessions.HolderOf(download.tab_id);
  CluAgentPage* page = PageOf(download.tab_id);
  if (download.again) {
    // Cancelled already: only its row in the downloads list is left.
    CluAgentDownloadWatch::Drop(download);
  }
  if (session.empty() || !page || sessions.PauseWaiting(download.tab_id)) {
    if (!download.again) {
      CluAgentDownloadWatch::Drop(download);
    }
    if (!session.empty()) {
      sessions.Log(session, "download", download.url.spec(), "refused: waiting for you");
    }
    return;
  }
  const GURL& at = page->web_contents()->GetLastCommittedURL();
  const AgentPause reason = ClassifyAgentDownload(at, page->facts().page);
  const std::string card = AgentDownloadText(download.url, download.name, at);
  const std::string tab_id = download.tab_id;
  sessions.Pause(session, tab_id, reason, "download", card,
                 base::BindOnce(
                     [](std::string session, AgentDownload download, bool allowed) {
                       CluAgentPage* page = CluAgentController::Get().PageOf(download.tab_id);
                       CluAgentSessions::Get().Log(session, "download", download.url.spec(),
                                                   allowed && page ? "started" : "stopped");
                       if (!allowed || !page) {
                         if (!download.again) {
                           CluAgentDownloadWatch::Drop(download);
                         }
                       } else if (download.again) {
                         StartDownload(page->web_contents(), download.url, download.referrer, download.name);
                       } else {
                         CluAgentDownloadWatch::Continue(download);
                       }
                     },
                     session, std::move(download)));
}

// ---- with the user ---------------------------------------------------------------------------------------------------

void CluAgentController::Handoff(Call call, CluAgentPage& page) {
  const std::string message(
      base::TrimWhitespaceASCII(TruncateAgentText(*call.args.FindString("message"), 300), base::TRIM_ALL));
  if (message.empty()) {
    std::move(call.done).Run(AgentTextResult("Say what the user should do", true));
    return;
  }
  if (IsEmptyAgentPage(call.tab_id)) {
    std::move(call.done).Run(AgentTextResult(
        "That page has a profile of its own with no data, and can't be a tab. Open the address again without empty and "
        "hand that over.",
        true));
    return;
  }
  if (IsWindowlessAgentPage(call.tab_id)) {
    // The user needs a tab to do it in. The page stays as it is, with its history and what was typed.
    std::optional<std::string> shown = ShowWindowlessAgentPage(call.tab_id);
    if (!shown || *shown != call.tab_id) {
      std::move(call.done).Run(AgentTextResult("That page could not be made a tab. Is a Rio window open?", true));
      return;
    }
  }
  const std::string session = call.session;
  const std::string tab_id = call.tab_id;
  CluAgentSessions::Get().Pause(
      session, tab_id, AgentPause::kHandoff, "handoff", message,
      base::BindOnce(
          [](Call call, bool done) {
            CluAgentController& self = CluAgentController::Get();
            CluAgentPage* page = self.PageOf(call.tab_id);
            if (!done || !page || !self.MayStillAnswer(call.session, call.tab_id, call.space_id)) {
              std::move(call.done).Run(AgentTextResult("The user stopped it", true));
              return;
            }
            // Whatever they did, the page is not the one the last snapshot saw.
            page->facts() = AgentTabFacts();
            std::move(call.done).Run(AgentTextResult(
                base::StrCat({"The user says it is done. ", AgentTabLine(page->web_contents()), "\nTake a new snapshot."})));
          },
          std::move(call)));
}

void CluAgentController::Notes(Call call, CluAgentPage& page) {
  PrefService* prefs = Profile::FromBrowserContext(page.web_contents()->GetBrowserContext())->GetPrefs();
  const std::string site = AgentNoteSite(page.web_contents()->GetLastCommittedURL());
  const std::string* text = call.args.FindString("text");
  if (!text) {
    const std::string note = AgentNoteText(prefs->GetDict(kAgentNotesPref), site);
    noted_[call.session].insert(site);
    std::move(call.done).Run(AgentTextResult(note.empty() ? base::StrCat({"No note about ", site}) : note));
    return;
  }
  ScopedDictPrefUpdate update(prefs, kAgentNotesPref);
  const std::string wrong = SetAgentNote(update.Get(), site, *text, base::Time::Now());
  CluAgentSessions::Get().Log(call.session, "notes", site, wrong.empty() ? "noted" : wrong);
  std::move(call.done).Run(AgentTextResult(wrong.empty() ? base::StrCat({"Noted for ", site}) : wrong, !wrong.empty()));
}

}  // namespace clu
