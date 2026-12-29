// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/multitask/clu_auto_pip_rules.h"

#include <algorithm>

namespace clu {
namespace {

// PictureInPictureWindowManager's kMinWindowSize and kMaxWindowSizeRatio.
constexpr gfx::Size kMinInnerSize(240, 52);
constexpr double kMaxWindowSizeRatio = 0.8;

}  // namespace

bool OcclusionLeavesTheSpace(AutoPipOcclusion reported,
                             const AutoPipWindowFacts& facts) {
  return reported == AutoPipOcclusion::kOccluded &&
         (!facts.on_active_space || facts.full_screen);
}

bool HeldForDisplayChange(AutoPipOcclusion reported,
                          AutoPipOcclusion last_forwarded,
                          std::optional<base::TimeDelta> since_display_change) {
  if (!since_display_change || *since_display_change >= kDisplayChangeSettle) {
    return false;
  }
  return reported != AutoPipOcclusion::kVisible ||
         last_forwarded == AutoPipOcclusion::kOccluded;
}

gfx::Rect AutoPipBoundsOnUserDisplay(const AutoPipPlacement& placement) {
  const gfx::Rect& work_area = placement.work_area;
  if (work_area.IsEmpty()) {
    return gfx::Rect();
  }
  gfx::Size margin = placement.frame_margin;
  margin.SetToMax(gfx::Size());

  gfx::Size size;
  if (placement.requested_inner.IsEmpty()) {
    size = gfx::Size(work_area.width() / 5, work_area.height() / 5);
  } else {
    size = placement.requested_inner;
    size.Enlarge(margin.width(), margin.height());
  }
  gfx::Size minimum = kMinInnerSize;
  minimum.Enlarge(margin.width(), margin.height());
  size.SetToMax(minimum);
  size.SetToMin(
      gfx::Size(static_cast<int>(work_area.width() * kMaxWindowSizeRatio),
                static_cast<int>(work_area.height() * kMaxWindowSizeRatio)));

  // PictureInPictureWindowManager's default position, measured from the work
  // area rather than the screen origin.
  const int buffer = static_cast<int>(((work_area.width() - size.width()) +
                                       (work_area.height() - size.height())) /
                                      2 * 0.02);
  gfx::Rect bounds(work_area.right() - size.width() - buffer,
                   work_area.bottom() - size.height() - buffer, size.width(),
                   size.height());
  bounds.AdjustToFit(work_area);
  return bounds;
}

}  // namespace clu
