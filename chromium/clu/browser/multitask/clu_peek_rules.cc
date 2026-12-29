// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/multitask/clu_peek_rules.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "base/strings/string_util.h"
#include "clu/browser/ui/views/frame/clu_look_tokens.h"
#include "ui/gfx/geometry/rect_conversions.h"
#include "ui/gfx/geometry/rect_f.h"
#include "url/url_constants.h"

namespace clu {

namespace {

constexpr int kMaxCardWidth = 1100;
// The card is 853 wide over a 1056 page card at a 1280 window.
constexpr double kCardWidthShare = 0.808;
constexpr int kMinCardWidth = 360;
constexpr int kMinCardHeight = 240;

bool Anchored(PeekSource source) {
  return source == PeekSource::kPinned || source == PeekSource::kFavorite;
}

}  // namespace

bool IsPeekableUrl(const GURL& url) {
  return url.is_valid() && url.SchemeIsHTTPOrHTTPS() && !url.host().empty();
}

std::string PeekHost(const GURL& url) {
  if (!IsPeekableUrl(url)) {
    return std::string();
  }
  std::string host = base::ToLowerASCII(url.host());
  if (host.starts_with("www.")) {
    host.erase(0, 4);
  }
  return host;
}

bool HostsDiffer(const GURL& a, const GURL& b) {
  const std::string ha = PeekHost(a);
  const std::string hb = PeekHost(b);
  return !ha.empty() && !hb.empty() && ha != hb;
}

PeekDecision ShouldPeek(const PeekInput& input) {
  if (!IsPeekableUrl(input.target_url) || input.post || input.form_submission) {
    return PeekDecision::kChromium;
  }
  const bool anchored_elsewhere = input.peek_other_sites &&
                                  Anchored(input.source) &&
                                  HostsDiffer(input.source_url, input.target_url);
  switch (input.via) {
    case PeekVia::kNavigate:
      // Only a plain click the page let through: script redirects and forms
      // navigate normally.
      return anchored_elsewhere && input.link_click &&
                     input.disposition == PeekDisposition::kCurrentTab
                 ? PeekDecision::kPeek
                 : PeekDecision::kChromium;
    case PeekVia::kOpenUrl:
      // Shift-click; Cmd and middle clicks keep their tabs, and the context
      // menu's Open Link in New Window opens a window.
      return input.peek_on_shift_click &&
                     input.disposition == PeekDisposition::kNewWindow &&
                     !input.sized && !input.from_browser
                 ? PeekDecision::kPeek
                 : PeekDecision::kChromium;
    case PeekVia::kNewContents:
      if (input.sized || input.disposition == PeekDisposition::kNewPopup) {
        return PeekDecision::kChromium;
      }
      if (input.disposition == PeekDisposition::kNewWindow) {
        return input.peek_on_shift_click ? PeekDecision::kPeek
                                         : PeekDecision::kChromium;
      }
      return input.disposition == PeekDisposition::kForegroundTab &&
                     anchored_elsewhere
                 ? PeekDecision::kPeek
                 : PeekDecision::kChromium;
  }
  return PeekDecision::kChromium;
}

PeekMediaRequest MediaRequestInPeek(bool hover_preview) {
  return hover_preview ? PeekMediaRequest::kHoldUntilKept
                       : PeekMediaRequest::kAsk;
}

bool PeekMayOpenWindow(bool hover_preview, bool renderer_initiated) {
  return !hover_preview || !renderer_initiated;
}

bool PeekBlocksPopup(bool renderer_initiated,
                     bool user_gesture,
                     bool site_allowed) {
  return renderer_initiated && !user_gesture && !site_allowed;
}

bool PeekKeepsForPopup(PeekDisposition disposition, bool sized) {
  return disposition == PeekDisposition::kNewPopup && sized;
}

gfx::Rect PeekCardRect(const gfx::Rect& page_rect) {
  const int width = std::max(
      kMinCardWidth,
      std::min(kMaxCardWidth, static_cast<int>(std::lround(page_rect.width() *
                                                           kCardWidthShare))));
  // The card spans the window's height less the inset top and bottom; the page card already sits
  // page_rect.y() below the window top, so only the rest of the inset is taken from the page.
  const int inset_y = std::max(0, look::kPeekInsetY - page_rect.y());
  const int height =
      std::max(kMinCardHeight, page_rect.height() - 2 * inset_y);
  const int x = static_cast<int>(
      std::lround(page_rect.x() + (page_rect.width() - width) / 2.0));
  const int y = static_cast<int>(
      std::lround(page_rect.y() + (page_rect.height() - height) / 2.0));
  return gfx::Rect(x, y, width, height);
}

std::string PeekDisplayHost(const GURL& url) {
  return url.is_valid() ? std::string(url.host()) : std::string();
}

OverlayPeekClose OverlayPeekCloseAction(PeekCloseFrom from,
                                        bool peek_open,
                                        bool capturing_peek_page) {
  if (!peek_open) {
    return OverlayPeekClose::kNothing;
  }
  return from == PeekCloseFrom::kScrim && capturing_peek_page
             ? OverlayPeekClose::kKeepForCapture
             : OverlayPeekClose::kClose;
}

bool HoverPreviewClosesAt(const gfx::Vector2d& moved, bool capturing_peek_page) {
  if (capturing_peek_page) {
    return false;
  }
  return std::abs(moved.x()) > kHoverLinkReach ||
         std::abs(moved.y()) > kHoverLinkReach;
}

bool HoverPreviewLeftCard(const gfx::Rect& card, const gfx::Point& cursor) {
  gfx::Rect reach = card;
  reach.Outset(kHoverLinkReach);
  return !reach.Contains(cursor);
}

bool OnHoverLink(const gfx::Point& origin, const gfx::Point& cursor) {
  const gfx::Vector2d moved = cursor - origin;
  return std::abs(moved.x()) <= kHoverLinkReach &&
         std::abs(moved.y()) <= kHoverLinkReach;
}

bool PeekEscape::Pressed(base::TimeTicks now,
                         bool repeat,
                         bool page_will_close) {
  // A held key is one press.
  if (repeat) {
    return false;
  }
  if (last_ && now - *last_ <= base::Milliseconds(kPeekEscAgainMs)) {
    Reset();
    return true;
  }
  last_ = now;
  page_will_close_ = page_will_close;
  return false;
}

bool PeekEscape::LeftByPage(bool repeat) {
  return !repeat && last_ && !page_will_close_;
}

void PeekEscape::Reset() {
  last_.reset();
  page_will_close_ = false;
}

gfx::Rect PeekRailRect(const gfx::Rect& card, int view_width) {
  const int x = std::min(card.right() + look::kPeekButtonGap,
                         view_width - look::kPeekButtonSize - 4);
  const float top =
      card.y() + look::kPeekFirstButtonCenterY - look::kPeekButtonSize / 2.f;
  // Three buttons on the pitch.
  const int height = 2 * look::kPeekButtonPitch + look::kPeekButtonSize;
  return gfx::ToEnclosingRect(
      gfx::RectF(x, top, look::kPeekButtonSize, height));
}

gfx::Rect PeekCloseButtonRect(const gfx::Rect& card, int view_width) {
  const gfx::Rect rail = PeekRailRect(card, view_width);
  const float top =
      card.y() + look::kPeekFirstButtonCenterY - look::kPeekButtonSize / 2.f;
  return gfx::ToEnclosingRect(gfx::RectF(rail.x(), top, look::kPeekButtonSize,
                                         look::kPeekButtonSize));
}

bool KeepsHoverPreview(bool from_hover,
                       bool left_button,
                       bool shift,
                       bool other_keys,
                       const gfx::Point& origin,
                       const gfx::Point& cursor,
                       bool on_close) {
  return from_hover && left_button && shift && !other_keys && !on_close &&
         OnHoverLink(origin, cursor);
}

}  // namespace clu
