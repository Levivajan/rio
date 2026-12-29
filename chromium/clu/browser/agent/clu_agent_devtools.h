// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_AGENT_CLU_AGENT_DEVTOOLS_H_
#define CLU_BROWSER_AGENT_CLU_AGENT_DEVTOOLS_H_

#include <map>
#include <string>
#include <string_view>

#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/values.h"
#include "content/public/browser/devtools_agent_host_client.h"

namespace content {
class DevToolsAgentHost;
class WebContents;
}  // namespace content

namespace clu {

// Rio's own DevTools client for one page an agent holds: the few protocol commands the tools need (page dialogs, a full
// page picture, PDF, a drag, a file input). It lives in the browser process, opens no port, and an agent never names a
// command: each is written out in clu_agent_*.cc. Browser process, UI thread.
class CluAgentDevTools : public content::DevToolsAgentHostClient {
 public:
  // The command's result, or its error as {"error": "..."} and `ok` false.
  using Result = base::OnceCallback<void(bool ok, base::DictValue result)>;
  using Event = base::RepeatingCallback<void(std::string_view method, const base::DictValue& params)>;

  CluAgentDevTools(content::WebContents* contents, Event event);
  CluAgentDevTools(const CluAgentDevTools&) = delete;
  CluAgentDevTools& operator=(const CluAgentDevTools&) = delete;
  // Unanswered commands answer an error.
  ~CluAgentDevTools() override;

  bool attached() const { return !!host_; }
  void Send(std::string_view method, base::DictValue params, Result done);

 private:
  // content::DevToolsAgentHostClient:
  void DispatchProtocolMessage(content::DevToolsAgentHost* host, base::span<const uint8_t> message) override;
  void AgentHostClosed(content::DevToolsAgentHost* host) override;
  std::string GetTypeForMetrics() override;

  void FailAll();

  scoped_refptr<content::DevToolsAgentHost> host_;
  Event event_;
  int last_id_ = 0;
  std::map<int, Result> waiting_;
};

}  // namespace clu

#endif  // CLU_BROWSER_AGENT_CLU_AGENT_DEVTOOLS_H_
