// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/agent/rio_cli_relay.h"

#include <optional>
#include <utility>

#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/strings/strcat.h"
#include "clu/browser/agent/clu_agent_tools.h"
#include "clu/browser/agent/rio_cli_args.h"

namespace clu {
namespace {

// The id of the initialize the relay repeats. No client sends it.
constexpr char kAgainId[] = "rio-relay-initialize";
constexpr int kMethodNotFound = -32601;
constexpr int kParseError = -32700;

std::string Json(const base::ValueView value) {
  std::string out;
  base::JSONWriter::Write(value, &out);
  return out;
}

std::string Answer(const base::Value& id, base::DictValue result) {
  return Json(base::DictValue().Set("jsonrpc", "2.0").Set("id", id.Clone()).Set("result", std::move(result))) + "\n";
}

std::string Error(const base::Value& id, int code, std::string_view message) {
  return Json(base::DictValue().Set("jsonrpc", "2.0").Set("id", id.Clone()).Set(
             "error", base::DictValue().Set("code", code).Set("message", message))) +
         "\n";
}

base::DictValue Refusal(std::string_view text) {
  return base::DictValue()
      .Set("content", base::ListValue().Append(base::DictValue().Set("type", "text").Set("text", text)))
      .Set("isError", true);
}

}  // namespace

RioRelay::RioRelay() = default;
RioRelay::~RioRelay() = default;

std::string RioRelay::RioOpened() {
  if (hello_.is_none()) {
    return std::string();
  }
  ++again_;
  return Json(base::DictValue()
                  .Set("jsonrpc", "2.0")
                  .Set("id", kAgainId)
                  .Set("method", "initialize")
                  .Set("params", hello_.Clone())) +
         "\n";
}

RioRelay::Out RioRelay::FromClient(std::string_view line, bool connected) {
  Out out;
  std::optional<base::Value> message = base::JSONReader::Read(line, base::JSON_PARSE_RFC);
  base::DictValue* call = message ? message->GetIfDict() : nullptr;
  const std::string* method = call ? call->FindString("method") : nullptr;
  const base::Value* id = call ? call->Find("id") : nullptr;
  if (method && *method == "initialize") {
    const base::DictValue* params = call->FindDict("params");
    hello_ = base::Value(params ? params->Clone() : base::DictValue());
  }
  if (connected) {
    if (method && id && !id->is_none()) {
      waiting_.insert_or_assign(Json(*id), id->Clone());
    }
    out.to_rio = base::StrCat({line, "\n"});
    return out;
  }
  if (!call) {
    out.to_client = Error(base::Value(), kParseError, "not a JSON-RPC request");
    return out;
  }
  if (!method || !id || id->is_none()) {
    // A notification, or an answer to nothing.
    return out;
  }
  if (*method == "initialize") {
    out.to_client =
        Answer(*id, base::DictValue()
                        .Set("protocolVersion", "2025-06-18")
                        .Set("capabilities", base::DictValue().Set("tools", base::DictValue()))
                        .Set("serverInfo", base::DictValue().Set("name", "Rio").Set("version", "1")));
  } else if (*method == "tools/list") {
    out.to_client = Answer(*id, AgentToolList());
  } else if (*method == "ping") {
    out.to_client = Answer(*id, base::DictValue());
  } else if (*method == "tools/call") {
    out.to_client = Answer(*id, Refusal(kRioUnreachableText));
  } else {
    out.to_client = Error(*id, kMethodNotFound, "no such method");
  }
  return out;
}

std::string RioRelay::FromRio(std::string_view line) {
  std::optional<base::Value> message = base::JSONReader::Read(line, base::JSON_PARSE_RFC);
  const base::Value* id = message && message->is_dict() ? message->GetDict().Find("id") : nullptr;
  if (id && again_ > 0 && id->is_string() && id->GetString() == kAgainId) {
    --again_;
    return std::string();
  }
  if (id) {
    waiting_.erase(Json(*id));
  }
  return base::StrCat({line, "\n"});
}

std::string RioRelay::RioClosed() {
  std::string out;
  for (const auto& [key, id] : waiting_) {
    out += Answer(id, Refusal("Rio closed, or the user turned agents off, before it answered. It may or may not be done."));
  }
  waiting_.clear();
  again_ = 0;
  return out;
}

}  // namespace clu
