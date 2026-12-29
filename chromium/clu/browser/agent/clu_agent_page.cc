// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/agent/clu_agent_page.h"

#include <utility>

#include "base/barrier_closure.h"
#include "base/functional/bind.h"
#include "base/json/json_writer.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/uuid.h"
#include "chrome/common/chrome_isolated_world_ids.h"
#include "clu/browser/agent/clu_agent_downloads.h"
#include "clu/browser/agent/clu_agent_scripts.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/weak_document_ptr.h"
#include "content/public/browser/web_contents.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "net/base/net_errors.h"
#include "net/base/schemeful_site.h"
#include "services/network/public/mojom/fetch_api.mojom.h"
#include "third_party/blink/public/mojom/devtools/console_message.mojom.h"
#include "third_party/blink/public/mojom/loader/resource_load_info.mojom.h"
#include "ui/gfx/geometry/vector2d_f.h"
#include "url/origin.h"

namespace clu {
namespace {

// How long a page gets to answer one of Rio's scripts, and to ask for a file after the click that should make it ask.
constexpr base::TimeDelta kScriptTimeout = base::Seconds(15);
constexpr base::TimeDelta kFileChooserTimeout = base::Seconds(5);
// The same for one of its frames, and how many of them are read.
constexpr base::TimeDelta kFrameTimeout = base::Seconds(3);
constexpr size_t kMaxFrames = 10;
// How long after an agent's input a page's new tab or window counts as made by it: Chromium's own user activation lasts
// as long.
constexpr base::TimeDelta kInputEcho = base::Seconds(5);
// What Rio keeps of a held page's console and requests.
constexpr size_t kMaxRows = 200;

std::string Json(const base::Value& value) {
  std::string out;
  base::JSONWriter::Write(value, &out);
  return out;
}

bool IsWeb(const url::Origin& origin) {
  return !origin.opaque() && (origin.scheme() == "https" || origin.scheme() == "http");
}

// The frames of the page's own site whose parent can't see into them: another origin than the parent's. Every frame on
// the way up is of that site too, so nothing inside another site's frame is read. A sandboxed frame has no site.
std::vector<content::RenderFrameHost*> FramesOfTheSite(content::RenderFrameHost& page) {
  std::vector<content::RenderFrameHost*> out;
  const url::Origin& top = page.GetLastCommittedOrigin();
  if (!IsWeb(top)) {
    return out;
  }
  const net::SchemefulSite site(top);
  page.ForEachRenderFrameHost([&](content::RenderFrameHost* frame) {
    if (out.size() >= kMaxFrames || !frame->GetParent() || frame->GetMainFrame() != &page || !frame->IsRenderFrameLive() ||
        frame->GetLastCommittedOrigin() == frame->GetParent()->GetLastCommittedOrigin()) {
      return;
    }
    for (content::RenderFrameHost* one = frame; one != &page; one = one->GetParent()) {
      const url::Origin& origin = one->GetLastCommittedOrigin();
      if (!IsWeb(origin) || net::SchemefulSite(origin) != site) {
        return;
      }
    }
    out.push_back(frame);
  });
  return out;
}

std::string_view TypeOf(network::mojom::RequestDestination destination) {
  using D = network::mojom::RequestDestination;
  switch (destination) {
    case D::kDocument:
      return "page";
    case D::kFrame:
    case D::kIframe:
      return "frame";
    case D::kScript:
      return "script";
    case D::kStyle:
      return "style";
    case D::kImage:
      return "image";
    case D::kFont:
      return "font";
    case D::kAudio:
    case D::kVideo:
      return "media";
    case D::kEmpty:
      return "fetch";
    default:
      return "other";
  }
}

}  // namespace

base::Value AgentTextResult(std::string_view text, bool error) {
  return base::Value(
      base::DictValue()
          .Set("content", base::ListValue().Append(base::DictValue().Set("type", "text").Set("text", text)))
          .Set("isError", error));
}

std::string AgentResultText(const base::Value& result) {
  const base::ListValue* content = result.is_dict() ? result.GetDict().FindList("content") : nullptr;
  std::string out;
  if (!content) {
    return out;
  }
  for (const base::Value& part : *content) {
    if (const std::string* text = part.is_dict() ? part.GetDict().FindString("text") : nullptr) {
      base::StrAppend(&out, {out.empty() ? "" : "\n", *text});
    }
  }
  return out;
}

bool IsAgentError(const base::Value& result) {
  return result.is_dict() && result.GetDict().FindBool("isError").value_or(false);
}

std::u16string AgentScriptCall(std::u16string_view script, std::initializer_list<base::Value> args) {
  std::u16string out = base::StrCat({script, u"("});
  bool first = true;
  for (const base::Value& arg : args) {
    base::StrAppend(&out, {first ? u"" : u",", base::UTF8ToUTF16(Json(arg))});
    first = false;
  }
  return out + u")";
}

AgentPageFacts AgentPageFactsFrom(const base::DictValue& page) {
  AgentPageFacts facts;
  facts.password_field = page.FindBool("password").value_or(false);
  facts.payment_field = page.FindBool("payment").value_or(false);
  if (const base::ListValue* frames = page.FindList("frames")) {
    for (const base::Value& host : *frames) {
      if (host.is_string() && facts.frame_hosts.size() < 30) {
        facts.frame_hosts.push_back(TruncateAgentText(host.GetString(), 253));
      }
    }
  }
  return facts;
}

base::DictValue AgentPageFactsValue(const AgentPageFacts& facts) {
  base::ListValue frames;
  for (const std::string& host : facts.frame_hosts) {
    frames.Append(host);
  }
  return base::DictValue()
      .Set("password", facts.password_field)
      .Set("payment", facts.payment_field)
      .Set("frames", std::move(frames));
}

AgentTabFacts::AgentTabFacts() = default;
AgentTabFacts::AgentTabFacts(AgentTabFacts&&) = default;
AgentTabFacts& AgentTabFacts::operator=(AgentTabFacts&&) = default;
AgentTabFacts::~AgentTabFacts() = default;

const AgentTargetFacts* AgentTabFacts::Target(const std::string& ref) const {
  auto it = targets.find(ref);
  return it != targets.end() ? &it->second : nullptr;
}

std::vector<AgentLine> AgentTabFacts::AllLines() const {
  std::vector<AgentLine> all = lines;
  all.insert(all.end(), frame_lines.begin(), frame_lines.end());
  return all;
}

AgentTabFacts AgentTabFactsFrom(std::string gen, const base::DictValue& page) {
  AgentTabFacts facts;
  facts.gen = std::move(gen);
  facts.page = AgentPageFactsFrom(page);
  facts.cut = page.FindBool("cut").value_or(false);
  facts.blocked = page.FindInt("blocked").value_or(0);
  if (const base::ListValue* refs = page.FindList("refs")) {
    for (const base::Value& ref : *refs) {
      const base::ListValue* row = ref.GetIfList();
      if (!row || row->size() != 4 || !(*row)[0].is_string() || !(*row)[1].is_string() || !(*row)[2].is_list() ||
          !(*row)[3].is_string() || !IsAgentRef((*row)[0].GetString())) {
        continue;
      }
      std::optional<AgentTargetFacts> target = AgentTargetFactsFrom((*row)[2].GetList());
      if (!target) {
        continue;
      }
      AgentLine line;
      line.ref = (*row)[0].GetString();
      line.role = TruncateAgentText((*row)[1].GetString(), 40);
      line.name = target->label;
      line.state = AgentStateText((*row)[3].GetString());
      facts.lines.push_back(std::move(line));
      facts.targets.insert_or_assign((*row)[0].GetString(), std::move(*target));
    }
  }
  if (const base::ListValue* shown = page.FindList("shown")) {
    for (const base::Value& ref : *shown) {
      if (ref.is_string()) {
        facts.shown.insert(ref.GetString());
      }
    }
  }
  return facts;
}

CluAgentPage::CluAgentPage(std::string tab_id,
                           content::WebContents* contents,
                           base::RepeatingCallback<void(const std::string&)> gone)
    : content::WebContentsObserver(contents), tab_id_(std::move(tab_id)), gone_(std::move(gone)) {}

CluAgentPage::~CluAgentPage() {
  // Before the members it answers through go.
  devtools_.reset();
  if (file_chooser_) {
    std::move(file_chooser_).Run(std::nullopt);
  }
}

void CluAgentPage::WebContentsDestroyed() {
  gone_.Run(std::string(tab_id_));
}

void CluAgentPage::DidFinishNavigation(content::NavigationHandle* navigation) {
  // Another document, or one back from the back/forward cache with its old refs: the last snapshot's facts are not its
  // facts, so every action waits for a new snapshot. A same-document navigation (pushState, replaceState, a fragment)
  // keeps the document and its refs; its URL is classified live at action time.
  if (!navigation->IsInPrimaryMainFrame() || !navigation->HasCommitted()) {
    return;
  }
  if (!navigation->IsSameDocument() || navigation->IsServedFromBackForwardCache()) {
    facts_ = AgentTabFacts();
    ++document_;
  } else {
    // The same document on another route shows other text: the next part of a read is refused.
    facts_.read_text.reset();
  }
}

void CluAgentPage::DidOpenRequestedURL(content::WebContents* new_contents,
                                       content::RenderFrameHost* source_render_frame_host,
                                       const GURL& url,
                                       const content::Referrer& referrer,
                                       WindowOpenDisposition disposition,
                                       ui::PageTransition transition,
                                       bool started_from_context_menu,
                                       bool renderer_initiated) {
  if (acting() && new_contents) {
    opened_ = new_contents->GetWeakPtr();
  }
}

void CluAgentPage::NoteAct() {
  refused_.clear();
  CluAgentDownloadWatch::Note(web_contents(), tab_id_);
}

void CluAgentPage::NoteInput() {
  input_at_ = base::TimeTicks::Now();
  opened_.reset();
  NoteAct();
}

bool CluAgentPage::acting() const {
  return !input_at_.is_null() && base::TimeTicks::Now() - input_at_ < kInputEcho;
}

content::WebContents* CluAgentPage::TakeOpened() {
  content::WebContents* opened = opened_.get();
  opened_.reset();
  return opened;
}

void CluAgentPage::OnDidAddMessageToConsole(content::RenderFrameHost* frame,
                                            blink::mojom::ConsoleMessageLevel level,
                                            const std::u16string& message,
                                            int32_t line,
                                            const std::u16string& source,
                                            const std::optional<std::u16string>& stack) {
  ConsoleRow row;
  row.level = level == blink::mojom::ConsoleMessageLevel::kVerbose   ? 0
              : level == blink::mojom::ConsoleMessageLevel::kInfo    ? 1
              : level == blink::mojom::ConsoleMessageLevel::kWarning ? 2
                                                                     : 3;
  // Cut before the secrets are looked for: a page can write megabytes.
  row.text = HideAgentSecrets(TruncateAgentText(base::UTF16ToUTF8(message.substr(0, 1000)), 1000));
  const std::string from = AgentUrlText(GURL(source), 160);
  if (!from.empty()) {
    base::StrAppend(&row.text, {" (", from, ":", base::NumberToString(line), ")"});
  }
  console_.push_back(std::move(row));
  if (console_.size() > kMaxRows) {
    console_.pop_front();
  }
}

void CluAgentPage::ResourceLoadComplete(content::RenderFrameHost* frame,
                                        const content::GlobalRequestID& request,
                                        const GURL& original_url,
                                        const blink::mojom::ResourceLoadInfo& info) {
  RequestRow row;
  row.method = TruncateAgentText(info.method, 16);
  row.url = AgentUrlText(info.final_url);
  row.type = TypeOf(info.request_destination);
  row.failed = info.net_error != net::OK || info.http_status_code >= 400;
  row.status = info.net_error != net::OK ? net::ErrorToShortString(info.net_error)
                                         : base::NumberToString(info.http_status_code);
  if (info.was_cached) {
    row.status += " cached";
  }
  requests_.push_back(std::move(row));
  if (requests_.size() > kMaxRows) {
    requests_.pop_front();
  }
}

void CluAgentPage::Run(std::u16string script, base::OnceCallback<void(base::Value)> done) {
  content::RenderFrameHost* frame = web_contents() ? web_contents()->GetPrimaryMainFrame() : nullptr;
  if (!frame || !frame->IsRenderFrameLive()) {
    std::move(done).Run(base::Value());
    return;
  }
  RunIn(*frame, std::move(script), kScriptTimeout, std::move(done));
}

void CluAgentPage::RunAt(int frame, std::u16string script, base::OnceCallback<void(base::Value)> done) {
  if (!frame) {
    Run(std::move(script), std::move(done));
    return;
  }
  content::RenderFrameHost* host = FrameAt(frame);
  if (!host) {
    std::move(done).Run(base::Value(base::DictValue().Set("error", "That frame is gone. Take a new snapshot.")));
    return;
  }
  RunIn(*host, std::move(script), kScriptTimeout, std::move(done));
}

content::RenderFrameHost* CluAgentPage::FrameAt(int number) const {
  auto it = frames_.find(number);
  content::RenderFrameHost* frame = it != frames_.end() ? it->second.AsRenderFrameHostIfValid() : nullptr;
  return frame && frame->IsRenderFrameLive() && web_contents() &&
                 frame->GetMainFrame() == web_contents()->GetPrimaryMainFrame()
             ? frame
             : nullptr;
}

int CluAgentPage::NumberOf(content::RenderFrameHost& frame) {
  if (frame.GetRenderWidgetHost() != frame.GetMainFrame()->GetRenderWidgetHost()) {
    return 0;
  }
  std::erase_if(frames_, [](const auto& entry) { return !entry.second.AsRenderFrameHostIfValid(); });
  for (const auto& [number, document] : frames_) {
    if (document.AsRenderFrameHostIfValid() == &frame) {
      return number;
    }
  }
  if (last_frame_ >= kAgentMaxFrameNumber) {
    return 0;
  }
  frames_.emplace(++last_frame_, frame.GetWeakDocumentPtr());
  return last_frame_;
}

void CluAgentPage::PlaceInPage(int frame,
                               gfx::PointF at,
                               base::OnceCallback<void(std::optional<Place>)> done) {
  content::RenderFrameHost* host = FrameAt(frame);
  if (!host) {
    std::move(done).Run(std::nullopt);
    return;
  }
  // The client outlives its commands: it answers them all before it goes, so each step may use it again.
  CluAgentDevTools* devtools = &this->devtools();
  const std::string id = host->GetDevToolsFrameToken().ToString();
  using Done = base::OnceCallback<void(std::optional<Place>)>;
  auto on_hit = [](std::string id, Place place, Done done, bool ok, base::DictValue result) {
    const std::string* hit = result.FindString("frameId");
    std::move(done).Run(ok && hit && *hit == id ? std::optional<Place>(place) : std::nullopt);
  };
  auto on_metrics = [](CluAgentDevTools* devtools, decltype(on_hit) on_hit, std::string id, gfx::PointF at, Done done,
                       bool ok, base::DictValue result) {
    const std::optional<double> x = result.FindDoubleByDottedPath("cssLayoutViewport.pageX");
    const std::optional<double> y = result.FindDoubleByDottedPath("cssLayoutViewport.pageY");
    if (!ok || !x || !y) {
      std::move(done).Run(std::nullopt);
      return;
    }
    const Place place{at, at + gfx::Vector2dF(static_cast<float>(*x), static_cast<float>(*y))};
    // This command counts from the page's top left corner, not the window's.
    devtools->Send("DOM.getNodeForLocation",
                   base::DictValue()
                       .Set("x", base::ClampRound(place.in_page.x()))
                       .Set("y", base::ClampRound(place.in_page.y())),
                   base::BindOnce(on_hit, std::move(id), place, std::move(done)));
  };
  auto on_box = [](CluAgentDevTools* devtools, decltype(on_metrics) on_metrics, decltype(on_hit) on_hit, std::string id,
                   gfx::PointF at, Done done, bool ok, base::DictValue result) {
    const base::ListValue* content = result.FindListByDottedPath("model.content");
    const std::optional<double> x = content && content->size() == 8 ? (*content)[0].GetIfDouble() : std::nullopt;
    const std::optional<double> y = content && content->size() == 8 ? (*content)[1].GetIfDouble() : std::nullopt;
    if (!ok || !x || !y) {
      std::move(done).Run(std::nullopt);
      return;
    }
    at.Offset(static_cast<float>(*x), static_cast<float>(*y));
    devtools->Send("Page.getLayoutMetrics", base::DictValue(),
                   base::BindOnce(on_metrics, base::Unretained(devtools), on_hit, std::move(id), at, std::move(done)));
  };
  devtools->Send(
      "DOM.getFrameOwner", base::DictValue().Set("frameId", id),
      base::BindOnce(
          [](CluAgentDevTools* devtools, decltype(on_box) on_box, decltype(on_metrics) on_metrics,
             decltype(on_hit) on_hit, std::string id, gfx::PointF at, Done done, bool ok, base::DictValue result) {
            const std::optional<int> node = result.FindInt("backendNodeId");
            if (!ok || !node) {
              std::move(done).Run(std::nullopt);
              return;
            }
            devtools->Send("DOM.getBoxModel", base::DictValue().Set("backendNodeId", *node),
                           base::BindOnce(on_box, base::Unretained(devtools), on_metrics, on_hit, std::move(id), at,
                                          std::move(done)));
          },
          base::Unretained(devtools), on_box, on_metrics, on_hit, id, at, std::move(done)));
}

void CluAgentPage::RunIn(content::RenderFrameHost& frame,
                         std::u16string script,
                         base::TimeDelta timeout,
                         base::OnceCallback<void(base::Value)> done) {
  // A frozen background page never runs the script: the timer answers for it.
  using Shared = base::RefCountedData<base::OnceCallback<void(base::Value)>>;
  auto shared = base::MakeRefCounted<Shared>(std::move(done));
  auto finish = [](scoped_refptr<Shared> shared, base::Value value) {
    if (shared->data) {
      std::move(shared->data).Run(std::move(value));
    }
  };
  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, base::BindOnce(finish, shared, base::Value()), timeout);
  // A navigation or a gone renderer drops the callback; the caller still gets an answer.
  frame.ExecuteJavaScriptInIsolatedWorld(
      std::move(script),
      mojo::WrapCallbackWithDefaultInvokeIfNotRun(base::BindOnce(finish, shared), base::Value()),
      ISOLATED_WORLD_ID_CHROME_INTERNAL);
}

void CluAgentPage::ReadFrames(int max_text,
                              bool urls,
                              base::OnceCallback<void(std::optional<std::vector<AgentFrame>>)> done) {
  content::RenderFrameHost* main = web_contents() ? web_contents()->GetPrimaryMainFrame() : nullptr;
  const std::vector<content::RenderFrameHost*> frames =
      main ? FramesOfTheSite(*main) : std::vector<content::RenderFrameHost*>();
  if (frames.empty()) {
    std::move(done).Run(std::vector<AgentFrame>());
    return;
  }
  // One row per frame, filled as each answers. A frame that has nothing to show has no host in the end.
  using Rows = base::RefCountedData<std::vector<AgentFrame>>;
  auto rows = base::MakeRefCounted<Rows>();
  rows->data.resize(frames.size());
  base::RepeatingClosure answered = base::BarrierClosure(
      frames.size(),
      base::BindOnce(
          [](base::WeakPtr<CluAgentPage> page, int document, scoped_refptr<Rows> rows,
             base::OnceCallback<void(std::optional<std::vector<AgentFrame>>)> done) {
            if (!page || page->document() != document) {
              std::move(done).Run(std::nullopt);
              return;
            }
            std::erase_if(rows->data, [](const AgentFrame& frame) { return frame.host.empty(); });
            std::move(done).Run(std::move(rows->data));
          },
          weak_.GetWeakPtr(), document_, rows, std::move(done)));
  for (size_t i = 0; i < frames.size(); ++i) {
    content::RenderFrameHost& frame = *frames[i];
    rows->data[i].host = TruncateAgentText(frame.GetLastCommittedOrigin().host(), 253);
    rows->data[i].address = AgentUrlText(frame.GetLastCommittedURL());
    const int number = NumberOf(frame);
    rows->data[i].number = number;
    // A random token of its own, as the page's snapshot has.
    const std::string gen = base::Uuid::GenerateRandomV4().AsLowercaseString();
    std::u16string script = base::StrCat(
        {kFrameScript, u"(", kSnapshotScript, u",", kReadScript, u",\"", base::UTF8ToUTF16(gen), u"\",",
         base::NumberToString16(max_text), urls ? u",true,\"" : u",false,\"",
         number ? base::StrCat({u"f", base::NumberToString16(number)}) : std::u16string(), u"\")"});
    RunIn(frame, std::move(script), kFrameTimeout,
          base::BindOnce(
              [](scoped_refptr<Rows> rows, size_t i, content::WeakDocumentPtr document, std::string gen,
                 base::RepeatingClosure answered, base::Value value) {
                AgentFrame& row = rows->data[i];
                const base::DictValue* found = value.GetIfDict();
                // Another document in the frame may be another site's.
                if (!document.AsRenderFrameHostIfValid() || (found && found->FindBool("hidden").value_or(false))) {
                  row = AgentFrame();
                } else if (found) {
                  AgentTabFacts facts = AgentTabFactsFrom(std::move(gen), *found);
                  row.answered = true;
                  row.page = std::move(facts.page);
                  row.lines = std::move(facts.lines);
                  row.cut = facts.cut;
                  row.gen = std::move(facts.gen);
                  row.blocked = facts.blocked;
                  if (row.number) {
                    for (AgentLine& line : row.lines) {
                      line.ref = AgentRefIn(row.number, line.ref);
                    }
                    for (auto& [ref, target] : facts.targets) {
                      row.targets.emplace(AgentRefIn(row.number, ref), std::move(target));
                    }
                  }
                  if (const std::string* text = found->FindString("text")) {
                    row.text = *text;
                  }
                }
                answered.Run();
              },
              rows, i, frame.GetWeakDocumentPtr(), gen, answered));
  }
}

CluAgentDevTools& CluAgentPage::devtools() {
  if (!devtools_ || !devtools_->attached()) {
    devtools_ = std::make_unique<CluAgentDevTools>(
        web_contents(), base::BindRepeating(&CluAgentPage::OnDevToolsEvent, base::Unretained(this)));
    devtools_->Send("Page.enable", base::DictValue(), base::DoNothing());
    // What the last client changed went with it.
    resized_ = false;
  }
  return *devtools_;
}

void CluAgentPage::OnDevToolsEvent(std::string_view method, const base::DictValue& params) {
  if (method == "Page.javascriptDialogOpening") {
    Dialog dialog;
    dialog.id = ++last_dialog_;
    const std::string* type = params.FindString("type");
    const std::string* message = params.FindString("message");
    dialog.type = type ? *type : "alert";
    dialog.message = message ? TruncateAgentText(*message, 1000) : std::string();
    dialog_ = std::move(dialog);
    const std::string text = DialogText();
    for (scoped_refptr<AgentAnswer>& answer : std::exchange(waiting_, {})) {
      if (answer->data) {
        std::move(answer->data).Run(AgentTextResult(text));
      }
    }
  } else if (method == "Page.javascriptDialogClosed") {
    dialog_.reset();
  } else if (method == "Page.fileChooserOpened" && file_chooser_) {
    const std::optional<int> node = params.FindInt("backendNodeId");
    const std::string* mode = params.FindString("mode");
    std::move(file_chooser_)
        .Run(node ? std::optional<FileChooser>(FileChooser{*node, mode && *mode == "selectMultiple"}) : std::nullopt);
  }
}

void CluAgentPage::AnswerOnDialog(scoped_refptr<AgentAnswer> answer) {
  std::erase_if(waiting_, [](const scoped_refptr<AgentAnswer>& one) { return !one->data; });
  waiting_.push_back(std::move(answer));
}

std::string CluAgentPage::DialogText() const {
  if (!dialog_) {
    return std::string();
  }
  if (dialog_->type == "beforeunload") {
    return "The page asks whether to leave it; what was typed there may be lost. Answer with dialog: accept leaves.";
  }
  return base::StrCat({"The page opened a dialog (", dialog_->type, "): ", Json(base::Value(dialog_->message)),
                       ". Answer it with dialog."});
}

void CluAgentPage::OnFileChooser(base::OnceCallback<void(std::optional<FileChooser>)> done) {
  if (file_chooser_) {
    std::move(file_chooser_).Run(std::nullopt);
  }
  file_chooser_ = std::move(done);
  const int wait = ++file_chooser_wait_;
  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(
          [](base::WeakPtr<CluAgentPage> page, int wait) {
            if (page && page->file_chooser_ && page->file_chooser_wait_ == wait) {
              std::move(page->file_chooser_).Run(std::nullopt);
            }
          },
          weak_.GetWeakPtr(), wait),
      kFileChooserTimeout);
}

}  // namespace clu
