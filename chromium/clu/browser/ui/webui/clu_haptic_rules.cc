// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/webui/clu_haptic_rules.h"

namespace clu {

bool DragHapticAllowed(bool enabled, base::TimeTicks now, base::TimeTicks last_tick) {
  return enabled && (last_tick.is_null() || now - last_tick >= kDragHapticMinGap);
}

}  // namespace clu
