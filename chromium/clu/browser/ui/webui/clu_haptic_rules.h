// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_UI_WEBUI_CLU_HAPTIC_RULES_H_
#define CLU_BROWSER_UI_WEBUI_CLU_HAPTIC_RULES_H_

#include "base/time/time.h"

namespace clu {

// The renderer keeps a sidebar drag to one tick a 60 Hz frame (HAPTIC_FRAME_MS in src/renderer/ui/tabs/sidebarDrag.ts)
// and counts a slot as ticked when it sends. This looser bound only stops a renderer that sends in a loop: two ticks
// the renderer sent 16 ms apart can arrive closer than that, and the second must still tick.
inline constexpr base::TimeDelta kDragHapticMinGap = base::Milliseconds(6);

// Whether a sidebar drag's slot tick (tabs.dragHaptic) may tick now: Advanced's "Haptic feedback when reordering
// tabs" (tabs.reorderHaptic) is on and the last slot tick, if any, was at least kDragHapticMinGap ago.
bool DragHapticAllowed(bool enabled, base::TimeTicks now, base::TimeTicks last_tick);

}  // namespace clu

#endif  // CLU_BROWSER_UI_WEBUI_CLU_HAPTIC_RULES_H_
