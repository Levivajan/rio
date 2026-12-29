// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_MULTITASK_CLU_AUTO_PIP_SPACE_FILTER_H_
#define CLU_BROWSER_MULTITASK_CLU_AUTO_PIP_SPACE_FILTER_H_

#include "clu/browser/multitask/clu_auto_pip_rules.h"
#include "ui/gfx/native_ui_types.h"

namespace clu {

// Brings a pop-out opened by leaving a window's Space to the user's Space,
// drawn (clu_auto_pip_rules.h). Two parts: a pass-through between every
// tab's window occlusion helper and its AutoPictureInPictureTabHelper that
// marks the tab when OcclusionLeavesTheSpace(), and a
// PictureInPictureWindowManager observer that moves a document pop-out of a
// marked tab onto the active Space, beside a full-screen app, without
// activating Rio, at the page's size on the user's display. It also
// holds reports back while the displays settle and then passes on the
// window's state (HeldForDisplayChange()). Once per process,
// before any tab exists (EnsureCluServiceFactoriesBuilt()). Auto-PiP on a tab
// switch and a window covered on the user's Space never get the mark.
void InstallAutoPipSpaceFilter();

// What macOS says about `window` (the opener for the rules, the pop-out for
// the browser tests). A null window is on no Space.
AutoPipWindowFacts AutoPipFactsForWindow(gfx::NativeWindow window);

// What macOS's display reconfiguration callback reports as a mirroring or a
// new display begins, for the browser tests. The filter then holds
// reports back for kDisplayChangeSettle.
void SimulateDisplayReconfigurationForTesting();

}  // namespace clu

#endif  // CLU_BROWSER_MULTITASK_CLU_AUTO_PIP_SPACE_FILTER_H_
