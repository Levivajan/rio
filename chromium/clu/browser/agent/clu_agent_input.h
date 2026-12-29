// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_AGENT_CLU_AGENT_INPUT_H_
#define CLU_BROWSER_AGENT_CLU_AGENT_INPUT_H_

#include <string_view>

#include "base/functional/callback.h"
#include "clu/browser/agent/clu_agent_rules.h"
#include "ui/gfx/geometry/point_f.h"

namespace content {
class WebContents;
}  // namespace content

namespace clu {

class CluAgentDevTools;

// Trusted input to a page an agent acts on. It goes to the main frame's own widget, never through the input router, so
// no other process's frame gets it, and never through the window: nothing comes to the front and the person keeps their
// focus. Points are CSS pixels of the viewport. The act script (clu_agent_scripts.h) checked the element first and
// guards what lands. Browser process, UI thread.

// Moves the mouse there and, with `count` above 0, clicks: `button` as AgentAction names it, `modifiers` kAgentShift
// and the like.
void SendAgentMouse(content::WebContents* contents, gfx::PointF point, std::string_view button, int count, int modifiers);
// RawKeyDown, Char for a key that types (Enter types "\r": a newline in a textarea, the implicit submit in a form
// field), KeyUp. Default actions follow: Tab moves focus, Backspace deletes, arrows move. Rio's own shortcuts never run.
void SendAgentKey(content::WebContents* contents, const AgentKeyStroke& stroke);
// Types `text` one character at a time; a new line is Enter. Returns how many keys that is.
int SendAgentText(content::WebContents* contents, std::string_view text);
int AgentTextKeys(std::string_view text);
// Presses at `from`, moves to `to` in steps and lets go, as one drag. Chromium's own drag for its input domain follows
// for draggable elements, so no system drag starts.
void SendAgentDrag(CluAgentDevTools& devtools, gfx::PointF from, gfx::PointF to, base::OnceCallback<void(bool ok)> done);

}  // namespace clu

#endif  // CLU_BROWSER_AGENT_CLU_AGENT_INPUT_H_
