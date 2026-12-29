// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/webui/clu_haptic.h"

#import <AppKit/AppKit.h>

#include "clu/browser/settings/clu_app_settings.h"
#include "clu/browser/settings/clu_settings_registry.h"
#include "clu/browser/ui/webui/clu_haptic_rules.h"

namespace clu {

namespace {
int g_reorder_haptics = 0;
int g_space_haptics = 0;
base::TimeTicks g_last_drag_haptic;
}  // namespace

void PerformAlignmentHaptic() {
  [NSHapticFeedbackManager.defaultPerformer
      performFeedbackPattern:NSHapticFeedbackPatternAlignment
             performanceTime:NSHapticFeedbackPerformanceTimeNow];
}

bool PerformReorderHaptic() {
  CluAppSettings* settings = CluAppSettings::Get();
  if (!settings || !settings->GetBool(kReorderHapticKey)) {
    return false;
  }
  ++g_reorder_haptics;
  PerformAlignmentHaptic();
  return true;
}

bool PerformDragHaptic() {
  CluAppSettings* settings = CluAppSettings::Get();
  const base::TimeTicks now = base::TimeTicks::Now();
  if (!DragHapticAllowed(settings && settings->GetBool(kReorderHapticKey), now,
                         g_last_drag_haptic)) {
    return false;
  }
  g_last_drag_haptic = now;
  PerformAlignmentHaptic();
  return true;
}

bool PerformSpaceHaptic() {
  CluAppSettings* settings = CluAppSettings::Get();
  if (!settings || !settings->GetBool(kSpaceHapticKey)) {
    return false;
  }
  ++g_space_haptics;
  PerformAlignmentHaptic();
  return true;
}

int SpaceHapticsForTesting() {
  return g_space_haptics;
}

int ReorderHapticsForTesting() {
  return g_reorder_haptics;
}

}  // namespace clu
