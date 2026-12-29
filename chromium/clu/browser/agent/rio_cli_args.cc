// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/agent/rio_cli_args.h"

#include <algorithm>
#include <utility>

#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/strings/levenshtein_distance.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversion_utils.h"
#include "clu/browser/agent/clu_agent_tools.h"

namespace clu {
namespace {

using Type = AgentToolParam::Type;

std::string Line(base::DictValue message) {
  std::string out;
  message.Set("jsonrpc", "2.0");
  base::JSONWriter::Write(message, &out);
  return out + "\n";
}

// "agent attach" and "agent detach" are the older words for attach and detach.
std::vector<std::string> Plain(std::vector<std::string> words) {
  if (words.size() >= 2 && words[0] == "agent" && (words[1] == "attach" || words[1] == "detach")) {
    words.erase(words.begin());
  }
  return words;
}

// The parameters a tool's words fill in order when they have no name: what it needs, or the tab when it needs nothing.
std::vector<std::string_view> InOrder(const AgentTool& tool, const std::vector<std::string>& words) {
  if (tool.name == "drag") {
    return {"ref", "to"};
  }
  if (tool.name == "scroll") {
    return {"direction"};
  }
  if (tool.name == "history") {
    return {"query"};
  }
  if (tool.name == "styles") {
    return {"ref", "names"};
  }
  if (tool.name == "emulate") {
    return {"width", "height"};
  }
  if (tool.name == "folder") {
    const std::string action = words.size() > 1 ? words[1] : std::string();
    return action == "create"   ? std::vector<std::string_view>{"action", "name"}
           : action == "delete" ? std::vector<std::string_view>{"action", "folder"}
                                : std::vector<std::string_view>{"action", "folder", "name"};
  }
  std::vector<std::string_view> names;
  for (const AgentToolParam& param : tool.params) {
    if (param.required) {
      names.push_back(param.name);
    }
  }
  if (names.empty()) {
    for (const AgentToolParam& param : tool.params) {
      if (param.name == "tab") {
        names.push_back(param.name);
      }
    }
  }
  return names;
}

const AgentToolParam* FindParam(const AgentTool& tool, std::string_view name) {
  std::string plain(name);
  std::ranges::replace(plain, '-', '_');
  for (const AgentToolParam& param : tool.params) {
    if (param.name == plain) {
      return &param;
    }
  }
  return nullptr;
}

// Sets `param` from what was typed. Says what is wrong, empty for nothing.
std::string SetArg(const AgentTool& tool, const AgentToolParam& param, const std::string& text, RioCliCall& call) {
  if (call.args.contains(param.name) && param.type != Type::kStrings) {
    return base::StrCat({param.name, " is given twice"});
  }
  switch (param.type) {
    case Type::kString:
      call.args.Set(param.name, text);
      return std::string();
    case Type::kInteger: {
      int number = 0;
      if (!base::StringToInt(text, &number)) {
        return base::StrCat({param.name, " is a whole number, not ", text});
      }
      call.args.Set(param.name, number);
      return std::string();
    }
    case Type::kBoolean: {
      const std::string word = base::ToLowerASCII(text);
      const bool yes = word == "true" || word == "yes" || word == "ok" || word == "1";
      if (!yes && word != "false" && word != "no" && word != "cancel" && word != "0") {
        return base::StrCat({param.name, " is true or false, not ", text});
      }
      call.args.Set(param.name, yes);
      return std::string();
    }
    case Type::kStrings: {
      base::ListValue* list = call.args.EnsureList(param.name);
      if (tool.name == "upload") {
        // A path may hold a comma.
        list->Append(text);
        return std::string();
      }
      for (std::string& one : base::SplitString(text, ",", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY)) {
        list->Append(std::move(one));
      }
      return std::string();
    }
    case Type::kCalls:
      if (text == "-") {
        call.calls_from_stdin = true;
        return std::string();
      }
      return SetRioBatchCalls(text, call) ? std::string()
                                          : R"(calls is JSON: [{"tool":"click","arguments":{"ref":"e2"}}])";
  }
  return std::string();
}

std::string FirstSentence(std::string_view text) {
  const size_t end = text.find(". ");
  return std::string(end == std::string_view::npos ? text : text.substr(0, end + 1));
}

std::string NoCommand(std::string_view word) {
  std::string_view near;
  size_t best = 3;
  for (const AgentTool& tool : AgentTools()) {
    const size_t distance = base::LevenshteinDistance(word, tool.name, 2);
    if (distance < best) {
      best = distance;
      near = tool.name;
    }
  }
  return base::StrCat({"no command named ", word, near.empty() ? "" : ". Did you mean ", near, near.empty() ? "" : "?"});
}

}  // namespace

const char kRioUnreachableText[] =
    "Rio is not running, or agents may not use it. The user can open Rio and turn on Let agents use Rio in its settings.";

RioCliCall::RioCliCall() = default;
RioCliCall::RioCliCall(RioCliCall&&) = default;
RioCliCall& RioCliCall::operator=(RioCliCall&&) = default;
RioCliCall::~RioCliCall() = default;

std::string RioHelp() {
  std::string text =
      "usage: rio <command> [words] [--name value]\n\n"
      "Works a page in the Rio the user has open. The user allows each space first.\n"
      "Start with: rio open <url>, rio snapshot, rio click e2.\n";
  std::string_view group;
  for (const AgentTool& tool : AgentTools()) {
    if (tool.group != group) {
      group = tool.group;
      base::StrAppend(&text, {"\n", group, "\n"});
    }
    base::StrAppend(&text, {"  ", tool.name, std::string(std::max<int>(1, 12 - static_cast<int>(tool.name.size())), ' '),
                            FirstSentence(tool.description), "\n"});
  }
  base::StrAppend(&text, {"\nOther\n"
                          "  help        rio help <command> says what a command takes.\n"
                          "  mcp         An MCP server on stdio, with the same commands as tools.\n"
                          "\nFor every command\n"
                          "  --client NAME   the name the user sees; RIO_AGENT_NAME sets it too\n"
                          "  --json          the whole answer as JSON\n"
                          "  --out FILE      where a picture or a PDF goes\n"
                          "\nEnds with 0 when it is done, 1 when Rio could not or may not do it, 2 for a wrong command "
                          "line, 3 when Rio can't be reached.\n"});
  return text;
}

std::string RioToolHelp(std::string_view name) {
  const AgentTool* tool = FindAgentTool(name);
  if (!tool) {
    return std::string();
  }
  const std::vector<std::string_view> order = InOrder(*tool, {});
  std::string line = base::StrCat({"usage: rio ", tool->name});
  for (std::string_view word : order) {
    const AgentToolParam* param = FindParam(*tool, word);
    const bool must = param && param->required;
    base::StrAppend(&line, {must ? " <" : " [", word, must ? ">" : "]"});
  }
  std::string rest;
  size_t widest = 0;
  for (const AgentToolParam& param : tool->params) {
    widest = std::max(widest, param.name.size());
  }
  for (const AgentToolParam& param : tool->params) {
    std::string choices(param.choices);
    base::ReplaceSubstringsAfterOffset(&choices, 0, "|", ", ");
    base::StrAppend(&rest, {"  --", param.name, std::string(widest - param.name.size() + 2, ' '), param.description,
                            choices.empty() ? "" : ": ", choices, param.required ? " (needed)" : "", "\n"});
    if (!std::ranges::contains(order, param.name)) {
      base::StrAppend(&line, {" [--", param.name, param.type == Type::kBoolean ? "" : " ...", "]"});
    }
  }
  return base::StrCat({line, "\n\n", tool->description, "\n", rest.empty() ? "" : "\n", rest});
}

bool SetRioBatchCalls(std::string_view json, RioCliCall& call) {
  std::optional<base::Value> parsed = base::JSONReader::Read(json, base::JSON_PARSE_RFC);
  if (!parsed || !parsed->is_list()) {
    return false;
  }
  call.args.Set("calls", std::move(*parsed));
  call.calls_from_stdin = false;
  return true;
}

std::optional<RioCliCall> ParseRioArgs(const std::vector<std::string>& args,
                                       const std::string& env_client,
                                       std::string* error) {
  RioCliCall call;
  call.client = env_client.empty() ? std::string("Terminal") : env_client;
  auto bad = [&](std::string why) {
    *error = std::move(why);
    return std::nullopt;
  };
  // First the command, so an option is read by what it means there; then the rest.
  std::vector<std::string> words;
  bool help = false;
  const AgentTool* tool = nullptr;
  // What came with a name, in order.
  std::vector<std::pair<const AgentToolParam*, std::string>> named;
  bool literal = false;
  for (size_t i = 0; i < args.size(); ++i) {
    const std::string& a = args[i];
    if (!literal && a == "--") {
      literal = true;
      continue;
    }
    if (!literal && (a == "--help" || a == "-h")) {
      help = true;
      continue;
    }
    if (literal || !a.starts_with("--")) {
      if (!tool) {
        words.push_back(a);
        words = Plain(std::move(words));
        // "agent" alone waits for its second word.
        if (words[0] != "agent") {
          tool = FindAgentTool(words[0]);
        }
        continue;
      }
      // name=value, for a name the tool has.
      const size_t equals = literal ? std::string::npos : a.find('=');
      const AgentToolParam* param = equals == std::string::npos ? nullptr : FindParam(*tool, a.substr(0, equals));
      if (param) {
        named.emplace_back(param, a.substr(equals + 1));
      } else {
        words.push_back(a);
      }
      continue;
    }
    const size_t equals = a.find('=');
    const std::string name = a.substr(2, equals == std::string::npos ? std::string::npos : equals - 2);
    std::optional<std::string> value;
    if (equals != std::string::npos) {
      value = a.substr(equals + 1);
    }
    if (name == "json" && !value) {
      call.json = true;
      continue;
    }
    const AgentToolParam* param = nullptr;
    if (name != "client" && name != "out") {
      if (!tool) {
        return bad(base::StrCat({"put --", name, " after the command"}));
      }
      param = FindParam(*tool, name);
      if (!param) {
        return bad(base::StrCat({tool->name, " has no --", name, ". rio help ", tool->name, " says what it takes"}));
      }
      if (param->type == Type::kBoolean && !value) {
        value = "true";
      }
    }
    if (!value) {
      if (i + 1 >= args.size()) {
        return bad(base::StrCat({"--", name, " needs a value"}));
      }
      value = args[++i];
    }
    if (param) {
      named.emplace_back(param, *value);
    } else if (value->empty()) {
      return bad(base::StrCat({"--", name, " needs a value"}));
    } else {
      (name == "client" ? call.client : call.out) = *value;
    }
  }
  if (words.empty() || words[0] == "help") {
    if (words.empty() && !help && !args.empty()) {
      return bad("no command");
    }
    call.kind = RioCliCall::Kind::kHelp;
    call.help = words.size() > 1 ? RioToolHelp(words[1]) : RioHelp();
    if (call.help.empty()) {
      return bad(NoCommand(words[1]));
    }
    return call;
  }
  if (words[0] == "mcp" && words.size() == 1) {
    call.kind = help ? RioCliCall::Kind::kHelp : RioCliCall::Kind::kMcp;
    call.help = help ? "usage: rio mcp\n\nAn MCP server on stdio. Settings, Agents adds it to the agents on this Mac.\n" : "";
    return call;
  }
  if (!tool) {
    return bad(NoCommand(words[0]));
  }
  if (help) {
    call.kind = RioCliCall::Kind::kHelp;
    call.help = RioToolHelp(tool->name);
    return call;
  }
  call.tool = std::string(tool->name);
  for (const auto& [param, value] : named) {
    if (std::string why = SetArg(*tool, *param, value, call); !why.empty()) {
      return bad(std::move(why));
    }
  }
  const std::vector<std::string_view> order = InOrder(*tool, words);
  size_t at = 0;
  for (size_t i = 1; i < words.size(); ++i) {
    // A named one is already there: the words fill the rest.
    while (at < order.size() && call.args.contains(order[at]) && FindParam(*tool, order[at])->type != Type::kStrings) {
      ++at;
    }
    if (at >= order.size()) {
      return bad(base::StrCat({"too many words for ", tool->name, ": ", words[i], ". rio help ", tool->name,
                               " says what it takes"}));
    }
    const AgentToolParam* param = FindParam(*tool, order[at]);
    if (std::string why = SetArg(*tool, *param, words[i], call); !why.empty()) {
      return bad(std::move(why));
    }
    // A list takes every word that is left.
    if (param->type != Type::kStrings) {
      ++at;
    }
  }
  if (call.calls_from_stdin) {
    return call;
  }
  if (std::string why = CheckAgentArgs(call.tool, call.args); !why.empty()) {
    return bad(std::move(why));
  }
  return call;
}

std::string RioInitializeLine(const std::string& client) {
  return Line(base::DictValue()
                  .Set("id", 0)
                  .Set("method", "initialize")
                  .Set("params", base::DictValue()
                                     .Set("protocolVersion", "2025-06-18")
                                     .Set("clientInfo", base::DictValue().Set("name", client))
                                     .Set("rio", base::DictValue().Set("cli", true))));
}

std::string RioCallLine(const RioCliCall& call) {
  return Line(base::DictValue()
                  .Set("id", 1)
                  .Set("method", "tools/call")
                  .Set("params", base::DictValue().Set("name", call.tool).Set("arguments", call.args.Clone())));
}

std::string RioTerminalText(std::string_view text) {
  std::string out;
  out.reserve(text.size());
  for (size_t i = 0; i < text.size(); ++i) {
    base_icu::UChar32 c = 0;
    const size_t start = i;
    if (!base::ReadUnicodeCharacter(text, &i, &c)) {
      out += "\xEF\xBF\xBD";
      continue;
    }
    const bool control = (c < 0x20 && c != '\n' && c != '\t') || (c >= 0x7F && c < 0xA0);
    const bool turns = c == 0x061C || c == 0x200E || c == 0x200F || (c >= 0x202A && c <= 0x202E) ||
                       (c >= 0x2066 && c <= 0x2069);
    if (control || turns) {
      out += base::StringPrintf("\\u%04x", static_cast<unsigned>(c));
    } else {
      out.append(text.substr(start, i - start + 1));
    }
  }
  return out;
}

std::string RioOutFile(const std::string& out, std::string_view fallback, int index) {
  std::string path = out.empty() ? std::string(fallback) : out;
  if (index > 0) {
    const size_t slash = path.rfind('/');
    const size_t name = slash == std::string::npos ? 0 : slash + 1;
    const size_t dot = path.rfind('.');
    path.insert(dot == std::string::npos || dot <= name ? path.size() : dot,
                base::StrCat({"-", base::NumberToString(index + 1)}));
  }
  return path;
}

}  // namespace clu
