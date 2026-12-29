// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_UI_WEBUI_CLU_PEEK_H_
#define CLU_BROWSER_UI_WEBUI_CLU_PEEK_H_

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/values.h"
#include "clu/browser/multitask/clu_peek_rules.h"
#include "clu/browser/ui/webui/clu_state_builder.h"
#include "content/public/browser/media_stream_request.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/browser/web_contents_observer.h"
#include "third_party/blink/public/mojom/window_features/window_features.mojom.h"
#include "ui/gfx/geometry/rect.h"

class BrowserWindowInterface;
class GURL;

namespace content {
struct Referrer;
class WebContents;
}  // namespace content

namespace clu {

class CluWindowState;

// One window's Peek: a
// page with no tab over the window's page area, in CluShell's CluPeekView. The
// under-peek overlay draws the scrim, the card animation, the host and the rail
// from windows[id].peek; the page attaches at the card once the overlay reports
// the open animation done, or after 250 ms. "Open as tab" hands the same
// WebContents to the window's strip as a Today row, so the page, its history
// and its state carry over without a reload. One Peek per window: a new one
// navigates the open Peek and replays the animation. Peeks are never stored.
class CluPeek : public content::WebContentsDelegate,
                public content::WebContentsObserver {
 public:
  enum class NavAction { kBack, kForward, kReload, kHardReload, kStop };

  explicit CluPeek(CluWindowState& window);
  CluPeek(const CluPeek&) = delete;
  CluPeek& operator=(const CluPeek&) = delete;
  ~CluPeek() override;

  bool is_open() const { return page_ != nullptr; }
  content::WebContents* page() { return page_.get(); }
  // The row the Peek opened over.
  const std::string& source_row_id() const { return source_row_id_; }

  // Hover previews: once the page has loaded, the on-device model writes two or three sentences about it
  // (windows[id].peek.summary), which the overlay shows beside the card. Only a Peek the hover opened asks.
  void Summarize();
  // Reader in Peek (beta.peekReader): reads the page's article in an isolated world, then hides the page so the
  // under-peek overlay draws the article column in the card; a page with too little text keeps the page and shows a
  // toast. HideReader() shows the page again. A new page or navigation leaves Reader.
  void ShowReader();
  void HideReader();
  bool reader_shown() const { return reader_.has_value(); }
  // A key in the under-peek overlay while Reader shows (CluShell::SetUnderPeekKeyHandler): a page command (Back,
  // Forward, Reload, Stop, Copy URL) acts on the Peek page, never on the tab under the Peek. True when handled.
  bool HandleReaderKey(const input::NativeWebKeyboardEvent& event);
  // The open Peek is a hover preview: another overlay opening closes it.
  // A site rule: the card shows a new page in `container` with this load, in the
  // same place and without replaying its opening. What the old page showed is gone, its history too.
  void ReloadIn(const std::string& container,
                const content::NavigationController::LoadURLParams& load);
  bool from_hover() const { return from_hover_ && is_open(); }
  // Where the card sits in the window.
  const gfx::Rect& card_rect() const { return card_rect_; }
  // The Shift+click on the link a hover preview shows: the preview becomes the clicked Peek, with no reload and no
  // replay, and stays until the user closes it.
  void Keep();
  // Every press on the Peek view comes here before a renderer sees it: on the Peek page (its PreHandleMouseEvent) and
  // on the under-peek overlay (CluShell::Client::PreHandlePeekChromeMouseEvent): the scrim, the card frame before the
  // page attaches and the summary strip above the page. A Shift press on the link a hover preview opened over keeps
  // the preview (CluWindowState::KeepHoverPreview), and that press and its release stay out of the renderer. The rail
  // is left to its buttons, so Close Peek always closes. True when the event was taken.
  enum class PressOn { kPage, kChrome };
  bool PreHandlePress(PressOn on, const blink::WebMouseEvent& event);
  // The bar at the card's top (Back, Forward, Reload, the site, Copy link); PEEK_BAR in PeekChrome.tsx.
  static constexpr int kBarHeight = 32;
  // The strip under the bar that holds the summary; PEEK_SUMMARY_STRIP in PeekChrome.tsx.
  static constexpr int kSummaryStrip = 76;
  // Opens `url` over row `source_row_id`, or loads it in the open Peek.
  void Open(const std::string& source_row_id,
            const GURL& url,
            const content::Referrer& referrer);
  // A page the source made (target=_blank, window.open) for `url` becomes the
  // Peek, opener and all. Returns it. A hover preview already showing `url`
  // is kept instead: `page` is deleted and this returns null.
  content::WebContents* Adopt(const std::string& source_row_id,
                              const GURL& url,
                              std::unique_ptr<content::WebContents> page);
  // Esc, Cmd+W, the scrim, the rail's Close, a tab or space switch: the page
  // goes, the overlay shrinks the card.
  void Close();
  // Close() without the shrink: the Peek view goes now and the page under it takes the next press (a hover preview
  // the cursor left).
  void CloseNow();
  // Cmd+Shift+O and the rail's Open as tab: the page becomes a Today row right
  // after a Today source, else at the top of the space's Today, and shows.
  // Returns the row id.
  std::optional<std::string> Expand();
  // A Cmd+click on Open as tab: the source tab loads the Peek's page, which it can go Back from, and the Peek closes.
  // Expand() when the source has no page here. False when neither could take it.
  bool ExpandInSource();
  // Cmd+Shift+T: the Peek closed last opens again over its source row, which shows first, when no tab closed after
  // it. Once per close; false when there is none.
  bool Reopen();
  // The rail's Open in split: the page becomes a Today row and a pane beside
  // the source. False (the Peek stays) when the source cannot take a second
  // pane.
  bool ToSplit();
  bool Nav(NavAction action);
  // peek.swipe: the card follows the fingers, `x` px to the right of its place (the overlay draws the card there; the
  // page's view moves here).
  void Follow(int x);
  // Copy URL on the Peek page (a page command while the Peek has focus).
  void CopyUrl(bool markdown);
  // A page command (nav.*, edit.copyUrl*, find.*, zoom.*) while the Peek
  // takes page commands: from the key table, the command bar, and Chromium's
  // menu items picked with the mouse (CluShell::Client::PeekPageCommand).
  // Nullopt when the Peek does not take it, so the window goes on; else whether
  // it would run (`run` false: Back without history, Stop while idle, Zoom at
  // its limit do not) or ran.
  std::optional<bool> RunPageCommand(std::string_view id, bool run);
  // The Peek page or Chromium's find bar on it has focus: page commands act on
  // the Peek, not on the tab under it.
  bool TakesPageCommands();
  // peek.animationDone: stale numbers are ignored.
  void AnimationDone(int seq);
  // The Peek page has keyboard focus: page commands act on it.
  bool HasFocus();
  // The page rect moved (a resize, the sidebar): the card follows.
  void Relayout();

  // windows[id].peek, and the under-peek overlay's "peek" surface (open, or
  // closing with its frame).
  std::optional<PeekSnapshot> Snapshot();
  std::optional<OverlaySurfaceSnapshot> Surface();

  // The pop-ups the page asked for without a click or key press (PeekBlocksPopup): opens one, or all of them, as the
  // page asked. False when there is none.
  bool ShowBlockedPopups(std::optional<int> popup_id);

  // content::WebContentsDelegate (the Peek page):
  content::WebContents* OpenURLFromTab(
      content::WebContents* source,
      const content::OpenURLParams& params,
      base::OnceCallback<void(content::NavigationHandle&)>
          navigation_handle_callback) override;
  content::WebContents* AddNewContents(
      content::WebContents* source,
      std::unique_ptr<content::WebContents> new_contents,
      const GURL& target_url,
      WindowOpenDisposition disposition,
      const blink::mojom::WindowFeatures& window_features,
      bool user_gesture,
      bool* was_blocked) override;
  void CloseContents(content::WebContents* source) override;
  content::KeyboardEventProcessingResult PreHandleKeyboardEvent(
      content::WebContents* source,
      const input::NativeWebKeyboardEvent& event) override;
  bool HandleKeyboardEvent(content::WebContents* source,
                           const input::NativeWebKeyboardEvent& event) override;
  // The page opened or closed something Esc closes (a dialog, a popover, a CloseWatcher); called on each change.
  void DidChangeCloseSignalInterceptStatus() override;
  // PreHandlePress(PressOn::kPage).
  bool PreHandleMouseEvent(content::WebContents* source,
                           const blink::WebMouseEvent& event) override;
  // The camera and mic go through Chromium's dispatcher, as a tab's do. Without
  // these a page in a Peek gets blank devices and NotSupportedError.
  void RequestMediaAccessPermission(
      content::WebContents* web_contents,
      const content::MediaStreamRequest& request,
      content::MediaResponseCallback callback) override;
  bool CheckMediaAccessPermission(content::RenderFrameHost* render_frame_host,
                                  const url::Origin& security_origin,
                                  blink::mojom::MediaStreamType type) override;
  // A page command's key down: runs it on the Peek page. True when it was one.
  bool RunPageCommand(const input::NativeWebKeyboardEvent& event);

  // content::WebContentsObserver (the Peek page):
  void DidFinishNavigation(content::NavigationHandle* handle) override;
  void TitleWasSet(content::NavigationEntry* entry) override;
  void DidStartLoading() override;
  void DidStopLoading() override;
  void DocumentOnLoadCompletedInPrimaryMainFrame() override;
  void PrimaryMainFrameRenderProcessGone(
      base::TerminationStatus status) override;

  // Tests: whether the page is attached at the card.
  bool attached_for_testing() const { return attached_; }
  // Tests: goes up by one for every open, replacement and close.
  int seq_for_testing() const { return seq_; }
  // Tests: the on-device model's reply as OnPageText() would bind it now
  // (test binaries carry no rio-ai), and the summary the strip shows.
  base::OnceCallback<void(std::optional<std::string>)>
  SummaryReplyForTesting();
  const std::optional<std::string>& summary_for_testing() const {
    return summary_;
  }

 private:
  struct Closing {
    int seq = 0;
    gfx::Rect origin_rect;
    gfx::Rect card_rect;
  };

  // Shows `page` as the Peek (a new seq, the card replays from the origin).
  void Show(const std::string& source_row_id,
            std::unique_ptr<content::WebContents> page);
  void Attach();
  void FinishClose();
  // A tabless page gets what a tab's page has for find, zoom and permission
  // prompts (TabFeatures::Init, as DocumentPipHost does for its page), and the
  // window as its embedding context, which the prompt bubbles anchor to.
  void ConfigurePage(content::WebContents* page);
  // Before the page leaves the Peek: Chromium's find bar goes back to the
  // active tab, and the embedding context goes (a tab sets its own).
  // `window_closing`: the window is torn down, nothing gets focus.
  void ReleasePage(bool window_closing);
  // Chromium's find bar tracks the Peek page (shown or not): it must let go
  // before the page goes.
  bool FindBarTracksPage();
  // ...and shows: page commands follow it to the Peek.
  bool FindBarOnPage();
  // The window closes: Chromium's find bar is torn down before this Peek, so
  // it lets go of the page now.
  void OnBrowserDidClose(BrowserWindowInterface* browser);
  // Cmd+F, Cmd+G and Cmd+Shift+G in the Peek: Chromium's find bar, on the Peek
  // page.
  void Find(bool find_next, bool forward);
  // The camera and mic requests a hover preview held (MediaRequestInPeek): the
  // click that keeps it, or Open as tab, asks Chromium; a page that goes first
  // answers them as dismissed.
  void AskHeldMediaRequests();
  void DismissHeldMediaRequests();
  // Takes the page out of the Peek view, for a tab or a split.
  std::unique_ptr<content::WebContents> TakePage();
  void PostClose();
  // Where the page sits: the card, below the bar, and below the summary strip once there is a summary.
  gfx::Rect PageBounds() const;
  void OnPageText(int seq, int token, base::Value text);
  void OnSummary(int seq, int token, std::optional<std::string> answer);
  void OnReaderText(int seq, base::Value value);
  // A kept press on the overlay: the Peek page takes the focus back from it.
  void FocusKeptPage(int seq);
  // A navigation for `url` over `source_row_id` is the Shift+click on the link the open hover preview shows: the same
  // URL, or, while the preview is still opening (kHoverPreviewRaceMs), any URL from that row, since a page may rewrite
  // the link's href on mousedown (old.reddit.com's outbound links, Facebook's link shim).
  bool IsClickOnHoverPreview(const std::string& source_row_id,
                             const GURL& url) const;

  // Holds back a window the page asked for: true when PeekBlocksPopup() says so.
  bool BlockPopup(const GURL& url,
                  const blink::mojom::WindowFeatures& features,
                  bool sized,
                  bool user_gesture);

  struct BlockedPopup {
    int id = 0;
    GURL url;
    blink::mojom::WindowFeatures features;
    // A popup window of its own; otherwise a Today tab.
    bool sized = false;
  };
  struct HeldMediaRequest {
    content::MediaStreamRequest request;
    content::MediaResponseCallback callback;
  };

  const raw_ref<CluWindowState> window_;
  std::unique_ptr<content::WebContents> page_;
  std::vector<HeldMediaRequest> held_media_requests_;
  std::vector<BlockedPopup> blocked_popups_;
  int next_popup_id_ = 1;
  std::string source_row_id_;
  std::string instance_id_;
  int seq_ = 0;
  bool attached_ = false;
  bool committed_ = false;
  bool want_summary_ = false;
  // Goes up when a kept hover preview drops the summary it asked for (Keep()).
  int summary_token_ = 0;
  bool from_hover_ = false;
  // The URL the last Open loaded, so a Shift+click on the link a hover preview already shows keeps it.
  GURL opened_url_;
  // The Peek Close() closed last, for Reopen(). In memory only.
  struct ClosedPeek {
    std::string source_row_id;
    GURL url;
    // The newest entry of the profile's closed stack at that time (ClosedEntry::seq), 0 for none.
    int closed_seq = 0;
  };
  std::optional<ClosedPeek> last_closed_;
  // The surface whose press kept a hover preview: its release stays out of the renderer too. Cleared with the page.
  std::optional<PressOn> swallow_mouse_up_;
  // A press kept a hover preview: the rest of its click sequence (a double-click's second press, click_count above 1)
  // and their releases stay out of the renderers too, so the scrim's pointerdown does not close the Peek just kept.
  // Ends at the next press that starts a sequence, and with the page.
  bool swallow_click_sequence_ = false;
  // When Summarize() made the open Peek a hover preview (kHoverPreviewRaceMs).
  base::TimeTicks hover_opened_at_;
  PeekEscape escape_;
  // The page has something open that the next Esc closes (DidChangeCloseSignalInterceptStatus).
  bool page_takes_esc_ = false;
  std::optional<std::string> summary_;
  std::optional<PeekReader> reader_;
  gfx::Rect origin_rect_;
  gfx::Rect card_rect_;
  // Follow()'s x.
  int follow_ = 0;
  std::optional<Closing> closing_;
  base::OneShotTimer attach_timer_;
  base::OneShotTimer close_timer_;
  base::CallbackListSubscription browser_did_close_subscription_;
  base::WeakPtrFactory<CluPeek> weak_ptr_factory_{this};
};

}  // namespace clu

#endif  // CLU_BROWSER_UI_WEBUI_CLU_PEEK_H_
