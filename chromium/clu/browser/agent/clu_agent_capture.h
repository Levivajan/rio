// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_AGENT_CLU_AGENT_CAPTURE_H_
#define CLU_BROWSER_AGENT_CLU_AGENT_CAPTURE_H_

#include <cstdint>
#include <optional>
#include <vector>

#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"

namespace content {
class WebContents;
}  // namespace content

// An agent's screenshot of a tab the user may not be looking at.
namespace clu {

// While the returned runner lives, `contents` keeps producing frames even if it is a background tab or in a hidden
// window. Nothing shows: the WebContents stays hidden, the page still reads document.visibilityState "hidden", and the
// tab's last active time doesn't move.
[[nodiscard]] base::ScopedClosureRunner HoldAgentPagePainting(content::WebContents* contents);

// A PNG of `contents` as it is now, null when no frame could be copied. The page paints only for the capture. `done`
// always runs, within 10 seconds, on the calling sequence. `contents` must have a live renderer: holding a tab that is
// not loaded would load it.
using AgentCaptureDone = base::OnceCallback<void(std::optional<std::vector<uint8_t>> png)>;
void CaptureAgentPage(content::WebContents* contents, AgentCaptureDone done);

}  // namespace clu

#endif  // CLU_BROWSER_AGENT_CLU_AGENT_CAPTURE_H_
