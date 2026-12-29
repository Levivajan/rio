// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_AGENT_CLU_AGENT_PAGE_H_
#define CLU_BROWSER_AGENT_CLU_AGENT_PAGE_H_

#include <deque>
#include <initializer_list>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/ref_counted.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "base/values.h"
#include "clu/browser/agent/clu_agent_devtools.h"
#include "clu/browser/agent/clu_agent_rules.h"
#include "clu/browser/agent/clu_agent_text.h"
#include "content/public/browser/weak_document_ptr.h"
#include "content/public/browser/web_contents_observer.h"
#include "ui/gfx/geometry/point_f.h"

namespace clu {

// What an agent's call answers with, once.
using AgentDone = base::OnceCallback<void(base::Value result)>;
// The same, shared by a call's own path, its time limit and the page's dialog: whichever comes first answers.
using AgentAnswer = base::RefCountedData<AgentDone>;

// A tool's text as MCP carries it.
base::Value AgentTextResult(std::string_view text, bool error = false);
// The text of a result AgentTextResult made, and whether it is an error.
std::string AgentResultText(const base::Value& result);
bool IsAgentError(const base::Value& result);
// `script` called with `args`, each a JSON literal.
std::u16string AgentScriptCall(std::u16string_view script, std::initializer_list<base::Value> args);

// The page facts a snapshot or act script found (pageOf), and the same as an act script takes them back.
AgentPageFacts AgentPageFactsFrom(const base::DictValue& page);
base::DictValue AgentPageFactsValue(const AgentPageFacts& facts);

// What a page's last snapshot found, for the sensitive-page check and for telling what an action changed: the page's
// facts, each ref's, and its lines. They go on every primary main-frame navigation to another document, back/forward
// cache restores included.
struct AgentTabFacts {
  AgentTabFacts();
  AgentTabFacts(AgentTabFacts&&);
  AgentTabFacts& operator=(AgentTabFacts&&);
  ~AgentTabFacts();

  const AgentTargetFacts* Target(const std::string& ref) const;

  // The snapshot's token in the page (window.__rioAgentGen), random per snapshot; empty before the first.
  std::string gen;
  AgentPageFacts page;
  // What the page's frames of the same site showed then: part of `page`, and of any newer facts of the page's script,
  // which can't see into them.
  AgentPageFacts frames;
  // With those of its frames ("f1e2").
  std::map<std::string, AgentTargetFacts> targets;
  // The snapshot's token in each frame that has refs, by its number.
  std::map<int, std::string> frame_gens;
  // Every control, and the refs the last snapshot's root and visible asked for.
  std::vector<AgentLine> lines;
  std::set<std::string> shown;
  // The controls of its frames that have refs.
  std::vector<AgentLine> frame_lines;
  std::vector<AgentLine> AllLines() const;
  // The page has more controls than Rio looks at.
  bool cut = false;
  // Input the page moved under the last action, which Rio held back.
  int blocked = 0;
  // The text of the read that took this snapshot, so every part of a long page shares its refs. Null before a read.
  std::optional<std::string> read_text;
  bool read_cut = false;
};
// The facts of what a snapshot or read script answered.
AgentTabFacts AgentTabFactsFrom(std::string gen, const base::DictValue& page);

// One page an agent holds, as Rio watches it: its last snapshot, its console and requests since the hold (secrets
// hidden, never written anywhere), the dialog it has open, and Rio's own DevTools client on it. Gone with the hold.
// Browser process, UI thread.
class CluAgentPage : public content::WebContentsObserver {
 public:
  struct Dialog {
    // Each dialog has its own number, so an answer never lands on a later one.
    int id = 0;
    // "alert", "confirm", "prompt" or "beforeunload".
    std::string type;
    std::string message;
  };
  struct ConsoleRow {
    // 0 verbose, 1 info, 2 warning, 3 error.
    int level = 1;
    std::string text;
  };
  struct RequestRow {
    std::string method;
    std::string url;
    std::string type;
    // The HTTP status, or what went wrong.
    std::string status;
    bool failed = false;
  };

  // The picker a page asked for: the field it is for, and whether that takes more than one file.
  struct FileChooser {
    int backend_node_id = 0;
    bool multiple = false;
  };

  // `gone` runs when the page closes; it may delete this.
  CluAgentPage(std::string tab_id, content::WebContents* contents, base::RepeatingCallback<void(const std::string&)> gone);
  ~CluAgentPage() override;

  const std::string& tab_id() const { return tab_id_; }
  // When Rio began to watch.
  base::Time since() const { return since_; }
  AgentTabFacts& facts() { return facts_; }
  const std::optional<Dialog>& dialog() const { return dialog_; }
  // Counts the documents the page showed, so a caller sees that another one came in.
  int document() const { return document_; }

  // `answer` is answered with the dialog's words when the page opens one before the call ends: the page's scripts stand
  // still until someone answers the dialog.
  void AnswerOnDialog(scoped_refptr<AgentAnswer> answer);
  // "The page opened a dialog: ..." for the open one.
  std::string DialogText() const;

  // Runs `script` in Rio's isolated world of the page. `done` always runs: a none value for a page that navigated away,
  // lost its renderer or didn't answer in 15 seconds.
  void Run(std::u16string script, base::OnceCallback<void(base::Value)> done);

  // The same in one of its frames, by its number in a ref; 0 is the page.
  void RunAt(int frame, std::u16string script, base::OnceCallback<void(base::Value)> done);
  // Null for a frame that went away or shows another document now.
  content::RenderFrameHost* FrameAt(int number) const;
  // Where a point of a frame is in the tab, or nothing when the mouse would meet something else there.
  struct Place {
    // From the top left corner of what the tab shows.
    gfx::PointF in_view;
    // From the page's own top left corner, however far it is scrolled.
    gfx::PointF in_page;
  };
  void PlaceInPage(int frame, gfx::PointF at, base::OnceCallback<void(std::optional<Place>)> done);

  // Reads the page's frames of its own site that its script can't see into (another origin), with their text up to
  // `max_text` characters, or without for 0. `urls` adds each link's address. `done` gets nothing when another document came in meanwhile.
  void ReadFrames(int max_text, bool urls, base::OnceCallback<void(std::optional<std::vector<AgentFrame>>)> done);

  // Rio's DevTools client on the page, attached on first use. Its Page domain is on, so dialogs are seen.
  CluAgentDevTools& devtools();
  // The page has a size other than its tab's (emulate).
  bool resized() const { return resized_ && devtools_ && devtools_->attached(); }
  void set_resized(bool resized) { resized_ = resized; }
  // Runs once when the page asks for a file while uploads are caught; false after 5 seconds without one.
  void OnFileChooser(base::OnceCallback<void(std::optional<FileChooser> chooser)> done);

  // An agent's input is about to reach the page, and whether it did a moment ago.
  void NoteInput();
  // An agent goes somewhere in the page, or its input does: a download that comes of it waits for the user
  // (CluAgentDownloadWatch).
  void NoteAct();
  // Why the page did not go where it was sent, once; empty when it did. An act forgets an older one.
  void set_refused(std::string refused) { refused_ = std::move(refused); }
  std::string TakeRefused() { return std::exchange(refused_, std::string()); }
  bool acting() const;
  // The page this one opened since the last NoteInput, once; null for none.
  content::WebContents* TakeOpened();

  const std::deque<ConsoleRow>& console() const { return console_; }
  const std::deque<RequestRow>& requests() const { return requests_; }

  base::WeakPtr<CluAgentPage> GetWeakPtr() { return weak_.GetWeakPtr(); }

 private:
  // content::WebContentsObserver:
  void WebContentsDestroyed() override;
  void DidFinishNavigation(content::NavigationHandle* navigation) override;
  void DidOpenRequestedURL(content::WebContents* new_contents,
                           content::RenderFrameHost* source_render_frame_host,
                           const GURL& url,
                           const content::Referrer& referrer,
                           WindowOpenDisposition disposition,
                           ui::PageTransition transition,
                           bool started_from_context_menu,
                           bool renderer_initiated) override;
  void OnDidAddMessageToConsole(content::RenderFrameHost* frame,
                                blink::mojom::ConsoleMessageLevel level,
                                const std::u16string& message,
                                int32_t line,
                                const std::u16string& source,
                                const std::optional<std::u16string>& stack) override;
  void ResourceLoadComplete(content::RenderFrameHost* frame,
                            const content::GlobalRequestID& request,
                            const GURL& original_url,
                            const blink::mojom::ResourceLoadInfo& info) override;

  // Run in `frame`, with its own time limit.
  void RunIn(content::RenderFrameHost& frame,
             std::u16string script,
             base::TimeDelta timeout,
             base::OnceCallback<void(base::Value)> done);
  void OnDevToolsEvent(std::string_view method, const base::DictValue& params);
  // `frame`'s number, the same for as long as it shows this document. 0 when input to the page can't reach it.
  int NumberOf(content::RenderFrameHost& frame);

  const std::string tab_id_;
  const base::Time since_ = base::Time::Now();
  base::RepeatingCallback<void(const std::string&)> gone_;
  AgentTabFacts facts_;
  int document_ = 0;
  std::map<int, content::WeakDocumentPtr> frames_;
  int last_frame_ = 0;
  std::optional<Dialog> dialog_;
  int last_dialog_ = 0;
  std::vector<scoped_refptr<AgentAnswer>> waiting_;
  std::unique_ptr<CluAgentDevTools> devtools_;
  bool resized_ = false;
  base::OnceCallback<void(std::optional<FileChooser>)> file_chooser_;
  int file_chooser_wait_ = 0;
  base::TimeTicks input_at_;
  base::WeakPtr<content::WebContents> opened_;
  std::string refused_;
  std::deque<ConsoleRow> console_;
  std::deque<RequestRow> requests_;
  base::WeakPtrFactory<CluAgentPage> weak_{this};
};

}  // namespace clu

#endif  // CLU_BROWSER_AGENT_CLU_AGENT_PAGE_H_
