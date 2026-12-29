// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/views/frame/clu_layout.h"

#include <algorithm>
#include <cmath>
#include <iterator>

#include "base/containers/span.h"

namespace clu {

namespace {

// Math.round() in JS: halves round up.
int RoundHalfUp(double value) {
  return static_cast<int>(std::floor(value + 0.5));
}

int NonNegative(int value) {
  return std::max(0, value);
}

double EaseOutCubic(double t) {
  return 1 - std::pow(1 - t, 3);
}

// easeOutExp in tween.ts: 1 - e^(-t / tau), scaled to land on 1 at the end of a tween of `ms`.
double EaseOutExp(double t, int ms) {
  const double end = 1 - std::exp(-static_cast<double>(ms) / kLibraryTauMs);
  return (1 - std::exp(-t * ms / kLibraryTauMs)) / end;
}

// look::kSidebarHideCurve at `t` (0 to 1 of the tween), linear between samples (hideEase in tween.ts).
double HideEase(double t) {
  const base::span<const look::CurvePoint> curve(look::kSidebarHideCurve);
  const double end = curve.back().ms;
  const double ms = std::clamp(t, 0.0, 1.0) * end;
  for (size_t i = 1; i < curve.size(); ++i) {
    const look::CurvePoint& a = curve[i - 1];
    const look::CurvePoint& b = curve[i];
    if (ms <= b.ms) {
      return b.ms > a.ms ? a.progress + (b.progress - a.progress) *
                                            (ms - a.ms) / (b.ms - a.ms)
                         : b.progress;
    }
  }
  return 1;
}

}  // namespace

int StoredSidebarWidth(double width) {
  if (!std::isfinite(width)) {
    return kSidebarWidth;
  }
  return std::clamp(RoundHalfUp(std::clamp(width, -1e6, 1e6)),
                    kSidebarMinWidth, kSidebarMaxWidth);
}

int EffectiveSidebarWidth(int stored, int window_width) {
  const int width = NonNegative(window_width);
  const int max =
      std::max(kSidebarMinWidth,
               std::min({kSidebarMaxWidth,
                         static_cast<int>(std::floor(width * 0.45)),
                         width - kMinPageRoom}));
  return std::min(max, StoredSidebarWidth(stored));
}

TitlebarReveal MeasureTitlebarReveal(float menu_bar_bottom,
                                     std::optional<float> button_center,
                                     double reveal,
                                     float menu_bar_height) {
  const auto points = [](float value) {
    return std::isfinite(value)
               ? static_cast<int>(std::lround(std::clamp(value, 0.f, 200.f)))
               : 0;
  };
  // The row moves by the menu bar's bottom edge, the bar window's top. The window keeps Rio's titlebar height on
  // the bar, so the buttons center kTrafficLightCenterY below that edge, on the moved row's controls. A card under
  // them clears their row, as far below their center as the menu bar's edge is above it (Rio's 47.5 pt row).
  const int buttons_row = points(button_center && std::isfinite(menu_bar_bottom)
                                     ? 2 * *button_center - menu_bar_bottom
                                     : menu_bar_bottom);
  // Mid-slide the menu bar leads the bar window: the row follows the menu bar's own edge.
  const bool sliding = std::isfinite(reveal) && reveal > 0 && reveal < 1 &&
                       std::isfinite(menu_bar_height) && menu_bar_height > 0;
  const int row_shift =
      sliding ? points(static_cast<float>(reveal) * menu_bar_height)
              : points(menu_bar_bottom);
  return TitlebarReveal{.row_shift = row_shift,
                        .bar_bottom = std::max(row_shift, buttons_row)};
}

ShellLayout ComputeShellLayout(const gfx::Size& content_size,
                               const ChromeState& chrome) {
  const int width = NonNegative(content_size.width());
  const int height = NonNegative(content_size.height());
  ShellLayout layout;
  layout.content_size = gfx::Size(width, height);
  const int docked = EffectiveSidebarWidth(chrome.sidebar_width, width);
  const int library =
      chrome.library_open
          ? std::min(std::max(kLibraryWidth, chrome.library_width),
                     NonNegative(width - kMinPageRoom))
          : 0;
  layout.effective_width = std::max(docked, library);
  // Full screen keeps the spacer: macOS reveals the window buttons there when the pointer reaches the top, so the
  // controls stay after them and never jump when they hide.
  layout.traffic_spacer = kTrafficSpacer;
  layout.sidebar_rect = gfx::Rect(0, 0, layout.effective_width, height);

  // A page that goes full screen fills the screen, as in any browser: no sidebar, no inset, square corners, no reveal.
  if (chrome.fullscreen && chrome.content_fullscreen) {
    layout.page_rect = gfx::Rect(0, 0, width, height);
    layout.hot_zone = std::nullopt;
    layout.radius = 0;
    layout.traffic_lights = false;
    return layout;
  }

  // With no sidebar row to hold the window buttons on macOS's revealed full-screen bar (sidebar hidden or
  // focus mode), the card moves down by exactly what the bar covers, the menu bar and the buttons' row, at each step.
  const int reveal_top = std::clamp(chrome.titlebar_cover, 0, 200);

  if (chrome.focus_mode) {
    layout.page_rect =
        gfx::Rect(kFocusGutter, reveal_top, NonNegative(width - kFocusGutter),
                  NonNegative(height - reveal_top));
    layout.hot_zone = gfx::Rect(0, 0, std::min(kFocusGutter, width), height);
    layout.radius = 0;
    layout.traffic_lights = false;
    return layout;
  }

  // Toolbar mode and the Developer Mode strip move the card down under the band (focus mode has neither).
  const int top =
      kCardInset + (chrome.toolbar || chrome.dev_strip ? kToolbarHeight : 0);
  if (chrome.sidebar_hidden) {
    // Toolbar mode's band and the Developer Mode strip sit under the bar, so the card moves down by the band too. The
    // floating sidebar's row holds the window buttons, so under it the card moves by the row shift alone.
    const int hidden_top =
        chrome.sidebar_peeking
            ? top + std::clamp(chrome.titlebar_reveal, 0, 200)
            : std::max(top, reveal_top + (chrome.toolbar || chrome.dev_strip
                                              ? kToolbarHeight
                                              : 0));
    layout.page_rect =
        gfx::Rect(kCardInset, hidden_top, NonNegative(width - kCardInset * 2),
                  NonNegative(height - hidden_top - kCardInset));
    // x 0 to kPeekZoneX inclusive: the rect's right edge is exclusive.
    layout.hot_zone =
        gfx::Rect(0, 0, std::min(kPeekZoneX + 1, width), height);
    layout.radius = kCardRadius;
    layout.traffic_lights = false;
    return layout;
  }

  // The sidebar's own right padding supplies the gap on the card's left. Its column moves down by the bar's row shift
  // (the menu bar's height), and the card, with toolbar mode's band or the Developer Mode strip over it, moves down by
  // the same shift, so the menu bar covers none of it.
  const int docked_top = top + std::clamp(chrome.titlebar_reveal, 0, 200);
  layout.page_rect = gfx::Rect(
      layout.effective_width, docked_top,
      NonNegative(width - layout.effective_width - kCardInset),
      NonNegative(height - docked_top - kCardInset));
  layout.hot_zone = std::nullopt;
  layout.radius = kCardRadius;
  layout.traffic_lights = true;
  return layout;
}

double EaseAt(double t, int ms, TweenCurve curve) {
  if (!(t > 0)) {
    return 0;
  }
  if (t >= 1 || ms <= 0) {
    return 1;
  }
  switch (curve) {
    case TweenCurve::kExp:
      return EaseOutExp(t, ms);
    case TweenCurve::kHide:
      return HideEase(t);
    case TweenCurve::kCubic:
      return EaseOutCubic(t);
  }
  return EaseOutCubic(t);
}

TweenCurve CurveOf(const SidebarAnim& anim) {
  return anim.exponential      ? TweenCurve::kExp
         : anim.to < anim.from ? TweenCurve::kHide
                               : TweenCurve::kCubic;
}

double TweenProgress(const SidebarAnim& anim, double now_ms) {
  if (anim.ms <= 0) {
    return 1;
  }
  const double t = (now_ms - static_cast<double>(anim.start_at_ms)) / anim.ms;
  // A NaN clock (never expected) lands the tween instead of freezing it.
  return std::isnan(t) ? 1 : EaseAt(t, anim.ms, CurveOf(anim));
}

gfx::Rect LerpRect(const gfx::Rect& from, const gfx::Rect& to,
                   double progress) {
  if (progress >= 1) {
    return to;
  }
  const auto lerp = [progress](int a, int b) {
    return RoundHalfUp(a + (b - a) * progress);
  };
  return gfx::Rect(lerp(from.x(), to.x()), lerp(from.y(), to.y()),
                   NonNegative(lerp(from.width(), to.width())),
                   NonNegative(lerp(from.height(), to.height())));
}

std::optional<gfx::Rect> DownloadsButtonAnchor(
    const ShellLayout& layout,
    const std::optional<gfx::Rect>& button,
    bool tweening) {
  if (!button || tweening || !layout.traffic_lights || button->IsEmpty() ||
      !layout.sidebar_rect.Contains(*button)) {
    return std::nullopt;
  }
  return *button;
}

gfx::Rect SplitHandleRect(const gfx::Size& area, bool side_by_side) {
  if (area.IsEmpty()) {
    return gfx::Rect();
  }
  const gfx::Size pill = side_by_side ? gfx::Size(2, 24) : gfx::Size(24, 2);
  return gfx::Rect((area.width() - pill.width()) / 2,
                   (area.height() - pill.height()) / 2, pill.width(),
                   pill.height());
}

}  // namespace clu
