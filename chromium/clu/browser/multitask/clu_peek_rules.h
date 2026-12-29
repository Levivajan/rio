// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_MULTITASK_CLU_PEEK_RULES_H_
#define CLU_BROWSER_MULTITASK_CLU_PEEK_RULES_H_

#include <optional>
#include <string>
#include <string_view>

#include "base/time/time.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/vector2d.h"
#include "url/gurl.h"

// When a link opens in Peek, and where the card sits. Pure, so clu_unittests covers it.
namespace clu {

// The row a link came from.
enum class PeekSource { kPinned, kFavorite, kNormal };

// How the request reached Chromium.
enum class PeekVia {
  // A same-tab navigation the page started (the navigation throttle).
  kNavigate,
  // WebContentsDelegate::OpenURLFromTab: a modified click (Shift opens a new
  // window, Cmd a background tab).
  kOpenUrl,
  // WebContentsDelegate::AddNewContents: target=_blank or window.open, with a
  // WebContents the page made.
  kNewContents,
};

// The dispositions the decision tells apart (ui::WindowOpenDisposition, mapped
// by the caller).
enum class PeekDisposition {
  kCurrentTab,
  kForegroundTab,
  kBackgroundTab,
  kNewWindow,
  kNewPopup,
  kOther,
};

enum class PeekDecision {
  // Open the target in the window's Peek.
  kPeek,
  // Leave the request to Chromium.
  kChromium,
};

struct PeekInput {
  PeekSource source = PeekSource::kNormal;
  GURL source_url;
  GURL target_url;
  PeekVia via = PeekVia::kNavigate;
  PeekDisposition disposition = PeekDisposition::kCurrentTab;
  // A main-frame link click the page let through with a user gesture
  // (NavigationHandle::WasInitiatedByLinkClick and HasUserGesture).
  bool link_click = false;
  // The request carries a body (a form POST). Never peeked: a Peek replays as
  // GET.
  bool post = false;
  bool form_submission = false;
  // window.open asked for a size or a popup: it stays a popup.
  bool sized = false;
  // The browser opened it, not a click in the page: the context menu's Open
  // Link in New Window, a menu or a command. It opens what was asked.
  bool from_browser = false;
  // Settings, Links: links.peekOnShiftClick (a Shift-click, or a page's new
  // window) and links.peekOtherSites (a pinned tab's or favorite's link to another site). Off, Chromium opens it.
  bool peek_on_shift_click = true;
  bool peek_other_sites = true;
};

// http and https only: Clu's normal URL policy handles every other scheme.
bool IsPeekableUrl(const GURL& url);

// The host for the Peek comparison: lowercase as GURL gives it (punycode), one
// leading "www." dropped. Empty for a URL that is not http(s) or has no host.
std::string PeekHost(const GURL& url);

// Two http(s) URLs whose hosts differ after dropping one leading "www.": any other difference opens a Peek, so
// subdomains, IP hosts and localhost count, and the 127.0.0.1 and localhost pair of the fixture server is cross-site.
bool HostsDiffer(const GURL& a, const GURL& b);

// The 05 table, on Chromium's inputs:
// - pinned or favorite source, plain cross-host link click, no form, no POST:
// Peek;
// - Shift-click (kNewWindow from OpenURLFromTab or a target=_blank link) in any
// tab: Peek;
// - target=_blank or window.open without size features from a pinned or
// favorite source to another host: Peek;
// - everything else (same host, Cmd-clicks, middle clicks, sized popups, form
// POSTs, other schemes): Chromium.
PeekDecision ShouldPeek(const PeekInput& input);

// A page in a Peek that asks for the camera or mic. A
// hover preview opened without a click, so its request waits for the click that
// keeps it: holding Shift over a link must not start a camera the site was
// allowed before.
enum class PeekMediaRequest { kAsk, kHoldUntilKept };
PeekMediaRequest MediaRequestInPeek(bool hover_preview);

// Whether a page in a Peek may open a new tab or window. A hover preview opened
// without a click, and a key press or click in it gives the page an activation
// without keeping it, so nothing the page asks for opens: the new tab would be
// outside the hold above. The browser's own UI (the context menu's Open Link in
// New Tab) is the user's choice and no page can claim it.
bool PeekMayOpenWindow(bool hover_preview, bool renderer_initiated);

// Whether a window the Peek's page asked for is held back as a blocked pop-up: no click or key press led to it, and the
// site may not open them (Chromium's pop-up setting). Chromium's own blocker belongs to a tab, and a Peek has none.
bool PeekBlocksPopup(bool renderer_initiated,
                     bool user_gesture,
                     bool site_allowed);

// Whether a page a Peek's page opened stays a popup window beside the Peek: window.open asked for a popup or a size, as
// a sign-in window does. The popup posts its answer to window.opener, so the Peek must stay. Any other new page is a
// Today tab and closes the Peek.
bool PeekKeepsForPopup(PeekDisposition disposition, bool sized);

// The card: centered in the page rect, min(1100, 86%) wide, 88% high, at least
// 360 by 240.
gfx::Rect PeekCardRect(const gfx::Rect& page_rect);

// The Peek's host label (windows[id].peek.host): the hostname as the URL has
// it.
std::string PeekDisplayHost(const GURL& url);

// Which press asks the under-peek overlay to close the Peek.
enum class PeekCloseFrom {
  // peek.close: the rail's Close Peek button, an explicit close.
  kRail,
  // peek.scrimClose: a press on the scrim beside the card.
  kScrim,
};

// What that close does.
enum class OverlayPeekClose {
  // No Peek is open.
  kNothing,
  // The Peek closes, and a Capture selecting on its page ends with it.
  kClose,
  // A Capture selects on the Peek page. Its selection takes only presses on the page
  // (image_editor::ScreenshotFlow), so a drag begun beside the card lands on the scrim: the Peek stays until the
  // capture ends, and Esc ends the capture first, then closes the Peek. The rail's Close still closes.
  kKeepForCapture,
};
OverlayPeekClose OverlayPeekCloseAction(PeekCloseFrom from,
                                        bool peek_open,
                                        bool capturing_peek_page);

// A hover preview closes once the cursor is this far (screen pt, either axis) from where it opened.
inline constexpr int kHoverLinkReach = 12;
// Whether a hover preview closes with the cursor `moved` from where it opened: past the link's reach, unless a
// Capture selects on the Peek page (the drag moves the cursor onto the card, and the Peek stays until it ends).
bool HoverPreviewClosesAt(const gfx::Vector2d& moved, bool capturing_peek_page);
// Once a Capture has selected on a hover preview, the watch measures from the Peek `card` instead (window pt, as
// `cursor`): the preview stays while the cursor is on the card and closes once it is past kHoverLinkReach from it.
bool HoverPreviewLeftCard(const gfx::Rect& card, const gfx::Point& cursor);

// Hover previews: a preview that opened with the cursor at `origin` (screen
// points) is still on its link while the cursor stays within kHoverLinkReach
// on either axis.
bool OnHoverLink(const gfx::Point& origin, const gfx::Point& cursor);

// The button rail just outside the card's top-right corner (Rail in
// PeekChrome.tsx), kept inside a Peek view `view_width` wide. Same coordinates
// as `card`.
gfx::Rect PeekRailRect(const gfx::Rect& card, int view_width);
// The rail's first button, Close Peek.
gfx::Rect PeekCloseButtonRect(const gfx::Rect& card, int view_width);

// A press anywhere on the Peek view while the Peek is a hover preview: a plain
// left-button Shift press (`left_button`, `shift`, no Control, Option or
// Command: `other_keys` false) on the link the preview opened over is the
// Shift+click on that link, so the preview becomes the clicked Peek and stays
// (no close, no reload, no replay). Any other press (a right or middle button,
// Control+Shift for the context menu) goes to the page as before. A press on
// the rail's Close Peek (`on_close`) closes; the rail's other two buttons sit
// at opacity 0 for their first 108 ms, so a Shift press there over the link
// keeps the preview too.
bool KeepsHoverPreview(bool from_hover,
                       bool left_button,
                       bool shift,
                       bool other_keys,
                       const gfx::Point& origin,
                       const gfx::Point& cursor,
                       bool on_close);

// Esc in the Peek page: the page gets it first, so it can close its own
// dialog or menu; an Esc it leaves alone closes the Peek. A second Esc soon after the first closes the Peek before the
// page sees it, so a page that keeps every Esc, or hangs, cannot hold the Peek open.
class PeekEscape {
 public:
  // Esc went down, before the page sees it. `page_will_close`: the page has a dialog, popover or CloseWatcher open that
  // this Esc closes; Blink does not report that press as handled. True when the Peek closes now.
  bool Pressed(base::TimeTicks now, bool repeat, bool page_will_close);
  // The page did not handle that Esc. True when the Peek closes.
  bool LeftByPage(bool repeat);
  // A new page or Peek starts over.
  void Reset();

 private:
  std::optional<base::TimeTicks> last_;
  bool page_will_close_ = false;
};
inline constexpr int kPeekEscAgainMs = 1000;

// Timings.
inline constexpr int kPeekAttachFallbackMs = 250;
inline constexpr int kPeekCloseFallbackMs = 250;
// A Shift+click reaches the tab's page while the hover preview of its link
// opens (the press came before the preview covered the page): the navigation
// it starts within this long of the preview opening, over the same row, is
// that click even when the page rewrote the link's href on mousedown.
inline constexpr int kHoverPreviewRaceMs = 250;

}  // namespace clu

#endif  // CLU_BROWSER_MULTITASK_CLU_PEEK_RULES_H_
