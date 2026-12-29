// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_SYSTEM_CLU_FOCUS_STATE_H_
#define CLU_BROWSER_SYSTEM_CLU_FOCUS_STATE_H_

#include <optional>

#include "clu/browser/system/clu_system_rules.h"

// The Focus filter macOS set for Rio (beta.focusFilters), alone in a target with no Clu dependencies so the window
// state can read it while building the space switcher. UI thread only.
namespace clu::system {

const std::optional<FocusFilter>& ActiveFocusFilter();
void SetActiveFocusFilter(std::optional<FocusFilter> filter);

}  // namespace clu::system

#endif  // CLU_BROWSER_SYSTEM_CLU_FOCUS_STATE_H_
