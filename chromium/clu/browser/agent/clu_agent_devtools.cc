// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/agent/clu_agent_devtools.h"

#include <optional>
#include <utility>

#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/strings/string_view_util.h"
#include "content/public/browser/devtools_agent_host.h"
#include "content/public/browser/web_contents.h"

namespace clu {
namespace {

base::DictValue ErrorOf(std::string_view text) {
  return base::DictValue().Set("error", text);
}

}  // namespace

CluAgentDevTools::CluAgentDevTools(content::WebContents* contents, Event event)
    : host_(content::DevToolsAgentHost::GetOrCreateFor(contents)), event_(std::move(event)) {
  if (host_ && !host_->AttachClient(this)) {
    host_ = nullptr;
  }
}

CluAgentDevTools::~CluAgentDevTools() {
  if (host_) {
    std::exchange(host_, nullptr)->DetachClient(this);
  }
  FailAll();
}

void CluAgentDevTools::Send(std::string_view method, base::DictValue params, Result done) {
  if (!host_) {
    std::move(done).Run(false, ErrorOf("The page went away"));
    return;
  }
  const int id = ++last_id_;
  std::string message;
  base::JSONWriter::Write(
      base::DictValue().Set("id", id).Set("method", method).Set("params", std::move(params)), &message);
  waiting_.emplace(id, std::move(done));
  host_->DispatchProtocolMessage(this, base::as_byte_span(message));
}

void CluAgentDevTools::DispatchProtocolMessage(content::DevToolsAgentHost* host, base::span<const uint8_t> message) {
  std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(base::as_string_view(message), base::JSON_PARSE_RFC);
  if (!dict) {
    return;
  }
  if (const std::optional<int> id = dict->FindInt("id")) {
    auto it = waiting_.find(*id);
    if (it == waiting_.end()) {
      return;
    }
    Result done = std::move(it->second);
    waiting_.erase(it);
    if (base::DictValue* result = dict->FindDict("result")) {
      std::move(done).Run(true, std::move(*result));
      return;
    }
    const std::string* error = dict->FindStringByDottedPath("error.message");
    std::move(done).Run(false, ErrorOf(error ? *error : "The page did not answer"));
    return;
  }
  const std::string* method = dict->FindString("method");
  const base::DictValue* params = dict->FindDict("params");
  if (method && event_) {
    const base::DictValue none;
    event_.Run(*method, params ? *params : none);
  }
}

void CluAgentDevTools::AgentHostClosed(content::DevToolsAgentHost* host) {
  host_ = nullptr;
  FailAll();
}

std::string CluAgentDevTools::GetTypeForMetrics() {
  return "Other";
}

void CluAgentDevTools::FailAll() {
  std::map<int, Result> waiting = std::exchange(waiting_, {});
  for (auto& [id, done] : waiting) {
    std::move(done).Run(false, ErrorOf("The page went away"));
  }
}

}  // namespace clu
