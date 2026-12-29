// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_UI_WEBUI_CLU_FULL_PAGE_CAPTURE_H_
#define CLU_BROWSER_UI_WEBUI_CLU_FULL_PAGE_CAPTURE_H_

#include <cstdint>
#include <string>

#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/timer/timer.h"
#include "content/public/browser/devtools_agent_host.h"
#include "content/public/browser/devtools_agent_host_client.h"
#include "third_party/skia/include/core/SkBitmap.h"

namespace content {
class WebContents;
}  // namespace content

namespace clu {

// File ▸ Capture Full Page: a picture of the page down to its end, past what the window shows. The DevTools protocol's
// own capture draws it (Page.captureScreenshot), through a client inside the browser that is attached for this one
// picture; no debugging port opens. Destroying it ends the capture without an answer.
class CluFullPageCapture : public content::DevToolsAgentHostClient {
 public:
  // Runs once, with an empty bitmap when the page could not be captured. It may destroy the capture.
  using Done = base::OnceCallback<void(const SkBitmap&)>;

  CluFullPageCapture(content::WebContents* contents, Done done);
  CluFullPageCapture(const CluFullPageCapture&) = delete;
  CluFullPageCapture& operator=(const CluFullPageCapture&) = delete;
  ~CluFullPageCapture() override;

  void Start();

  // content::DevToolsAgentHostClient:
  void DispatchProtocolMessage(content::DevToolsAgentHost* host,
                               base::span<const uint8_t> message) override;
  void AgentHostClosed(content::DevToolsAgentHost* host) override;
  bool IsTrusted() override;
  bool MayReadLocalFiles() override;
  bool MayWriteLocalFiles() override;

 private:
  void Send(const std::string& message);
  void Detach();
  // Ends without a picture, on a later task: the client must not go while the agent host is calling it.
  void FailSoon();
  void Finish(const SkBitmap& bitmap);

  base::WeakPtr<content::WebContents> contents_;
  Done done_;
  scoped_refptr<content::DevToolsAgentHost> host_;
  // The message whose answer comes next.
  int waiting_for_ = 0;
  base::OneShotTimer limit_;
  base::WeakPtrFactory<CluFullPageCapture> weak_ptr_factory_{this};
};

}  // namespace clu

#endif  // CLU_BROWSER_UI_WEBUI_CLU_FULL_PAGE_CAPTURE_H_
