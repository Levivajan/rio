// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/notch/clu_notch_rules.h"

#include <algorithm>
#include <string>

#include "clu/browser/commands/clu_shortcuts.h"
#include "ui/gfx/geometry/insets.h"

namespace clu {

namespace {

// A notch is never taller than the menu bar area or wider than half the screen; anything else is junk insets.
constexpr int kMaxNotchHeight = 64;

int CenteredX(const gfx::Rect& within, int center_x, int width) {
  const int x = center_x - width / 2;
  return std::clamp(x, within.x(), std::max(within.x(), within.right() - width));
}

}  // namespace

NotchGeometry ComputeNotch(const NotchScreen& screen) {
  NotchGeometry geometry;
  const int width =
      screen.bounds.width() - screen.aux_left_width - screen.aux_right_width;
  if (screen.bounds.IsEmpty() || screen.safe_area_top <= 0 ||
      screen.safe_area_top > kMaxNotchHeight || screen.aux_left_width <= 0 ||
      screen.aux_right_width <= 0 || width <= 0 ||
      width > screen.bounds.width() / 2) {
    return geometry;
  }
  geometry.has_notch = true;
  geometry.notch =
      gfx::Rect(screen.bounds.x() + screen.aux_left_width, screen.bounds.y(),
                width, screen.safe_area_top);
  return geometry;
}

gfx::Rect CommandPanelBounds(const NotchScreen& screen) {
  const NotchGeometry geometry = ComputeNotch(screen);
  const int width = std::min(kNotchCommandWidth, screen.bounds.width());
  if (geometry.has_notch) {
    const int height = std::min(kNotchCommandHeight, screen.bounds.height());
    return gfx::Rect(
        CenteredX(screen.bounds, geometry.notch.CenterPoint().x(), width),
        screen.bounds.y(), width, height);
  }
  const gfx::Rect area =
      screen.work_area.IsEmpty() ? screen.bounds : screen.work_area;
  const int top = area.y() + kNotchlessDropGap;
  const int height =
      std::max(0, std::min(kNotchCommandHeight, area.bottom() - top));
  return gfx::Rect(CenteredX(area, area.CenterPoint().x(), width), top, width,
                   height);
}

gfx::Rect NowPlayingPillBounds(const NotchScreen& screen) {
  const NotchGeometry geometry = ComputeNotch(screen);
  if (!geometry.has_notch) {
    return gfx::Rect();
  }
  gfx::Rect pill = geometry.notch;
  pill.Inset(gfx::Insets::TLBR(0, -kNowPlayingWing, 0, -kNowPlayingWing));
  return pill;
}

gfx::Rect NowPlayingExpandedBounds(const NotchScreen& screen) {
  const gfx::Rect pill = NowPlayingPillBounds(screen);
  if (pill.IsEmpty()) {
    return gfx::Rect();
  }
  const int width = std::max(pill.width(), kNowPlayingCardWidth);
  return gfx::Rect(CenteredX(screen.bounds, pill.CenterPoint().x(), width),
                   pill.y(), width,
                   pill.height() + kNowPlayingCardGap + kNowPlayingCardHeight);
}

std::optional<CommandAccelerator> NotchCommandBarChord(
    const base::DictValue& custom_shortcuts,
    base::span<const CommandSpec> table) {
  const base::Value* value = custom_shortcuts.Find(kNotchCommandBarShortcutId);
  if (value && value->is_none()) {
    return std::nullopt;
  }
  const std::optional<CommandAccelerator> chord =
      value && value->is_string() && IsAssignableChord(value->GetString())
          ? ParseChord(value->GetString())
          : ParseChord(kNotchCommandBarDefaultChord);
  if (!chord) {
    return std::nullopt;
  }
  const auto same = [&chord](const CommandAccelerator& other) {
    return other.key == chord->key && other.modifiers == chord->modifiers;
  };
  for (const CommandKeys& keys : ResolveShortcuts(table, custom_shortcuts)) {
    if (keys.primary && same(*keys.primary)) {
      return std::nullopt;
    }
    for (const CommandAlt& alt : keys.alts) {
      if (same(alt.accelerator)) {
        return std::nullopt;
      }
    }
  }
  return chord;
}

std::optional<CommandAccelerator> NotchCommandBarChord(
    const base::DictValue& custom_shortcuts) {
  return NotchCommandBarChord(custom_shortcuts, CommandTable());
}

bool IsFullScreenWindowRect(const gfx::Rect& window,
                            const NotchScreen& screen) {
  if (window.IsEmpty() || screen.bounds.IsEmpty()) {
    return false;
  }
  if (window == screen.bounds) {
    return true;
  }
  const NotchGeometry geometry = ComputeNotch(screen);
  if (!geometry.has_notch) {
    return false;
  }
  gfx::Rect below = screen.bounds;
  below.Inset(gfx::Insets::TLBR(geometry.notch.height(), 0, 0, 0));
  return window == below;
}

bool ShouldShowNowPlaying(const NowPlayingInputs& inputs) {
  return inputs.switch_on && inputs.has_notch && inputs.playing &&
         !inputs.full_screen && !inputs.screen_sharing;
}

}  // namespace clu
