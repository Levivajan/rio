// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_UI_WEBUI_CLU_HAPTIC_H_
#define CLU_BROWSER_UI_WEBUI_CLU_HAPTIC_H_

namespace clu {

// The sidebar's width lock: the trackpad's alignment tick, as macOS gives when a dragged item snaps.
void PerformAlignmentHaptic();

// A sidebar drop that moved tabs: the same tick, unless Advanced's "Haptic feedback when reordering tabs"
// (tabs.reorderHaptic) is off. True when it ticked.
bool PerformReorderHaptic();

// A sidebar drag's drop target entered a new slot (tabs.dragHaptic): the same tick, unless the switch is off or the
// last slot tick was less than a frame ago (DragHapticAllowed()). True when it ticked.
bool PerformDragHaptic();

// A sidebar swipe set off toward another space (spaces.swipe's begin with a direction): the same tick, unless
// Advanced's "Haptic feedback when switching spaces" (spaces.switchHaptic) is off. True when it ticked. It ticks here
// and not where the swipe lands: the trackpad only taps under a finger, and a flick lifts before it lands.
bool PerformSpaceHaptic();

// How many times PerformReorderHaptic() ticked in this process.
int ReorderHapticsForTesting();

// How many times PerformSpaceHaptic() ticked in this process.
int SpaceHapticsForTesting();

}  // namespace clu

#endif  // CLU_BROWSER_UI_WEBUI_CLU_HAPTIC_H_
