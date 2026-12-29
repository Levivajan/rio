// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/agent/clu_agent_config.h"

#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/json/string_escape.h"
#include "base/strings/strcat.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/values.h"

namespace clu {
namespace {

constexpr char kNotSafe[] = "Rio can't change this file safely";

bool IsSpace(char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

bool IsBlank(std::string_view text) {
  return std::ranges::all_of(text, IsSpace);
}

// The file's own line end.
std::string_view NewLine(std::string_view text) {
  return text.find("\r\n") != std::string_view::npos ? "\r\n" : "\n";
}

// ---- JSON ------------------------------------------------------------------------------------------------------------

// Where one member of an object is. The text parsed as strict JSON before this looks at it.
struct Member {
  std::string key;
  size_t start = 0;
  size_t value = 0;
  size_t end = 0;
};
struct Object {
  // Of the braces.
  size_t open = 0;
  size_t close = 0;
  std::vector<Member> members;
};

size_t SkipSpace(std::string_view text, size_t at) {
  while (at < text.size() && IsSpace(text[at])) {
    ++at;
  }
  return at;
}

// Past the string that starts at `at`.
size_t SkipString(std::string_view text, size_t at) {
  for (++at; at < text.size() && text[at] != '"'; ++at) {
    if (text[at] == '\\') {
      ++at;
    }
  }
  return std::min(at + 1, text.size());
}

size_t SkipValue(std::string_view text, size_t at) {
  if (at < text.size() && text[at] == '"') {
    return SkipString(text, at);
  }
  int depth = 0;
  while (at < text.size()) {
    const char c = text[at];
    if (c == '"') {
      at = SkipString(text, at);
      continue;
    }
    if (c == '{' || c == '[') {
      ++depth;
    } else if (c == '}' || c == ']') {
      if (depth == 0) {
        return at;
      }
      if (--depth == 0) {
        return at + 1;
      }
    } else if (depth == 0 && (c == ',' || IsSpace(c))) {
      return at;
    }
    ++at;
  }
  return at;
}

Object ReadObject(std::string_view text, size_t open) {
  Object object;
  object.open = open;
  size_t at = SkipSpace(text, open + 1);
  while (at < text.size() && text[at] == '"') {
    Member member;
    member.start = at;
    const size_t key_end = SkipString(text, at);
    std::optional<base::Value> key = base::JSONReader::Read(text.substr(at, key_end - at), base::JSON_PARSE_RFC);
    member.key = key && key->is_string() ? key->GetString() : std::string();
    at = SkipSpace(text, key_end);
    // The colon.
    member.value = SkipSpace(text, at + 1);
    member.end = SkipValue(text, member.value);
    at = SkipSpace(text, member.end);
    object.members.push_back(std::move(member));
    if (at < text.size() && text[at] == ',') {
      at = SkipSpace(text, at + 1);
    }
  }
  object.close = at;
  return object;
}

// The one member named `key`; null for none. `twice` is set when there are more, which no two readers agree on.
const Member* Only(const Object& object, std::string_view key, bool& twice) {
  const Member* found = nullptr;
  for (const Member& member : object.members) {
    if (member.key == key) {
      twice |= found != nullptr;
      found = &member;
    }
  }
  return found;
}

// The spaces before the text at `at`, when only spaces are before it on its line.
std::optional<std::string> IndentAt(std::string_view text, size_t at) {
  const size_t line = text.rfind('\n', at);
  const size_t start = line == std::string_view::npos ? 0 : line + 1;
  const std::string_view before = text.substr(start, at - start);
  return line != std::string_view::npos && IsBlank(before) ? std::optional<std::string>(before) : std::nullopt;
}

base::DictValue Entry(const AgentConfigFile& file, std::string_view command, const base::DictValue* old) {
  // An environment or a timeout the user gave it stays.
  base::DictValue entry = old ? old->Clone() : base::DictValue();
  if (file.stdio_type) {
    entry.Set("type", "stdio");
  }
  entry.Set("command", command);
  entry.Set("args", base::ListValue().Append("mcp"));
  return entry;
}

std::string Quoted(std::string_view text) {
  std::string out;
  base::EscapeJSONString(text, /*put_in_quotes=*/true, &out);
  return out;
}

// `entry` over several lines, its members one `step` deeper than `indent`; on one line with no step.
std::string EntryText(const base::DictValue& entry,
                      const std::optional<std::string>& indent,
                      std::string_view step,
                      std::string_view line) {
  std::string out = "{";
  bool first = true;
  // What everyone writes first, then the rest.
  std::vector<std::string> keys;
  for (const char* key : {"type", "command", "args"}) {
    if (entry.contains(key)) {
      keys.push_back(key);
    }
  }
  for (const auto [key, value] : entry) {
    if (!std::ranges::contains(keys, key)) {
      keys.push_back(key);
    }
  }
  for (const std::string& key : keys) {
    std::string value;
    base::JSONWriter::Write(*entry.Find(key), &value);
    base::StrAppend(&out, {first ? "" : ",", indent ? base::StrCat({line, *indent, step}) : std::string(first ? "" : " "),
                           Quoted(key), ": ", value});
    first = false;
  }
  return base::StrCat({out, indent ? base::StrCat({line, *indent}) : std::string(), "}"});
}

struct Found {
  base::DictValue root;
  Object top;
  // The servers' member of the top object and their object, when there is one.
  std::optional<Object> servers;
  std::optional<Member> entry;
};

std::optional<Found> ReadJson(const AgentConfigFile& file, std::string_view text) {
  std::optional<base::Value> parsed = base::JSONReader::Read(text, base::JSON_PARSE_RFC);
  if (!parsed || !parsed->is_dict()) {
    return std::nullopt;
  }
  Found found;
  found.root = std::move(parsed->GetDict());
  found.top = ReadObject(text, SkipSpace(text, 0));
  bool twice = false;
  const Member* servers = Only(found.top, file.key, twice);
  if (servers && !found.root.FindDict(file.key)) {
    return std::nullopt;
  }
  if (servers) {
    found.servers = ReadObject(text, servers->value);
    if (const Member* entry = Only(*found.servers, kAgentConfigEntry, twice)) {
      found.entry = *entry;
    }
  }
  return twice ? std::nullopt : std::optional<Found>(std::move(found));
}

// The step members are indented by: what the top object's first member stands at, else two spaces.
std::string StepOf(std::string_view text, const Object& top) {
  if (!top.members.empty()) {
    if (std::optional<std::string> indent = IndentAt(text, top.members.front().start); indent && !indent->empty()) {
      return *indent;
    }
  }
  return "  ";
}

// `text` with `member` as the last member of `object`, whose own line is indented by `indent` (null: all on one line).
std::string Insert(std::string_view text,
                   const Object& object,
                   std::string_view member,
                   const std::optional<std::string>& indent,
                   std::string_view step,
                   std::string_view line) {
  const std::string lead = indent ? base::StrCat({line, *indent, step}) : std::string();
  if (object.members.empty()) {
    return base::StrCat({text.substr(0, object.open + 1), lead, member, indent ? base::StrCat({line, *indent}) : "",
                         text.substr(object.close)});
  }
  const size_t at = object.members.back().end;
  return base::StrCat({text.substr(0, at), indent ? "," : ", ", lead, member, text.substr(at)});
}

// Nothing but Rio's entry differs between the two: checked on every edit, so a slip never reaches the file.
bool OnlyRioDiffers(const AgentConfigFile& file, base::DictValue before, std::string_view after) {
  std::optional<base::Value> parsed = base::JSONReader::Read(after, base::JSON_PARSE_RFC);
  if (!parsed || !parsed->is_dict()) {
    return false;
  }
  for (base::DictValue* root : {&before, &parsed->GetDict()}) {
    root->EnsureDict(file.key)->Remove(kAgentConfigEntry);
  }
  return before == parsed->GetDict();
}

// ---- TOML ------------------------------------------------------------------------------------------------------------

// A header, or a key with its value over as many lines as it takes.
struct Statement {
  size_t start = 0;
  // Past its line end.
  size_t end = 0;
  bool header = false;
  // An array of tables, [[like this]].
  bool array = false;
  // A header's dotted name, or a key's.
  std::vector<std::string> name;
  // A key's value, spaces around it and its comment left out.
  std::string_view value;
};

// Past the TOML string that starts at `at`, npos when it doesn't end.
size_t SkipTomlString(std::string_view text, size_t at) {
  const char quote = text[at];
  const std::string three(3, quote);
  if (text.substr(at, 3) == three) {
    for (at += 3; at < text.size(); ++at) {
      if (quote == '"' && text[at] == '\\') {
        ++at;
      } else if (text.substr(at, 3) == three) {
        at += 3;
        // Up to two more quotes belong to the string.
        while (at < text.size() && text[at] == quote) {
          ++at;
        }
        return at;
      }
    }
    return std::string_view::npos;
  }
  for (++at; at < text.size() && text[at] != '\n'; ++at) {
    if (quote == '"' && text[at] == '\\') {
      ++at;
    } else if (text[at] == quote) {
      return at + 1;
    }
  }
  return std::string_view::npos;
}

// A dotted name from `at` up to `end`, in any quotes. Null for one that is not a name.
std::optional<std::vector<std::string>> TomlName(std::string_view text, size_t at, size_t end) {
  std::vector<std::string> name;
  while (true) {
    while (at < end && (text[at] == ' ' || text[at] == '\t')) {
      ++at;
    }
    if (at >= end) {
      return std::nullopt;
    }
    if (text[at] == '"' || text[at] == '\'') {
      const size_t past = SkipTomlString(text, at);
      if (past == std::string_view::npos || past > end) {
        return std::nullopt;
      }
      const std::string_view raw = text.substr(at, past - at);
      if (raw.front() == '"') {
        std::optional<base::Value> plain = base::JSONReader::Read(raw, base::JSON_PARSE_RFC);
        if (!plain || !plain->is_string()) {
          return std::nullopt;
        }
        name.push_back(plain->GetString());
      } else {
        name.emplace_back(raw.substr(1, raw.size() - 2));
      }
      at = past;
    } else {
      const size_t start = at;
      while (at < end && (base::IsAsciiAlphaNumeric(text[at]) || text[at] == '_' || text[at] == '-')) {
        ++at;
      }
      if (at == start) {
        return std::nullopt;
      }
      name.emplace_back(text.substr(start, at - start));
    }
    while (at < end && (text[at] == ' ' || text[at] == '\t')) {
      ++at;
    }
    if (at >= end) {
      return name;
    }
    if (text[at++] != '.') {
      return std::nullopt;
    }
  }
}

// Every header and key of the file. Null for a file this reader doesn't follow to its end: Rio leaves it alone then.
std::optional<std::vector<Statement>> ReadToml(std::string_view text) {
  std::vector<Statement> out;
  size_t at = 0;
  while (at < text.size()) {
    const size_t line = at;
    at = SkipSpace(text, at);
    if (at >= text.size()) {
      break;
    }
    if (text[at] == '#') {
      at = std::min(text.find('\n', at), text.size());
      continue;
    }
    Statement one;
    // A statement starts at its line, past the blank lines before it.
    const size_t line_start = text.rfind('\n', at);
    one.start = line_start == std::string_view::npos || line_start < line ? line : line_start + 1;
    one.header = text[at] == '[';
    one.array = text.substr(at, 2) == "[[";
    const size_t name_start = at + (one.array ? 2 : one.header ? 1 : 0);
    size_t name_end = name_start;
    while (name_end < text.size() && text[name_end] != (one.header ? ']' : '=')) {
      if (text[name_end] == '\n') {
        return std::nullopt;
      }
      if (text[name_end] == '"' || text[name_end] == '\'') {
        name_end = SkipTomlString(text, name_end);
        if (name_end == std::string_view::npos) {
          return std::nullopt;
        }
        continue;
      }
      ++name_end;
    }
    std::optional<std::vector<std::string>> name =
        name_end < text.size() ? TomlName(text, name_start, name_end) : std::nullopt;
    if (!name) {
      return std::nullopt;
    }
    one.name = std::move(*name);
    at = name_end + (one.array ? 2 : 1);
    if (!one.header) {
      while (at < text.size() && (text[at] == ' ' || text[at] == '\t')) {
        ++at;
      }
    }
    // The value, to the end of a line that no bracket or string holds open.
    const size_t value = at;
    size_t value_end = at;
    int depth = 0;
    while (at < text.size() && (depth > 0 || text[at] != '\n')) {
      const char c = text[at];
      if (c == '#') {
        at = std::min(text.find('\n', at), text.size());
        continue;
      }
      if (c == '"' || c == '\'') {
        at = SkipTomlString(text, at);
        if (at == std::string_view::npos) {
          return std::nullopt;
        }
        value_end = at;
        continue;
      }
      depth += c == '[' || c == '{' ? 1 : c == ']' || c == '}' ? -1 : 0;
      ++at;
      if (!IsSpace(c)) {
        value_end = at;
      }
    }
    if (depth != 0 || (one.header ? value_end != value : value_end == value)) {
      return std::nullopt;
    }
    one.value = text.substr(value, value_end - value);
    at = std::min(at + 1, text.size());
    one.end = at;
    out.push_back(std::move(one));
  }
  return out;
}

struct TomlRio {
  std::vector<Statement> all;
  // Rio's table in `all`, its header first, up to the next header; empty for none.
  size_t first = 0;
  size_t last = 0;
};

// Null for a file Rio leaves alone: one it can't read, or with the servers or Rio's entry written inline.
std::optional<TomlRio> ReadTomlRio(std::string_view text) {
  std::optional<std::vector<Statement>> all = ReadToml(text);
  if (!all) {
    return std::nullopt;
  }
  TomlRio out;
  std::vector<std::string> table;
  for (size_t i = 0; i < all->size(); ++i) {
    const Statement& one = (*all)[i];
    if (one.header) {
      table = one.name;
      const bool servers = !table.empty() && table[0] == "mcp_servers";
      if (servers && one.array && (table.size() == 1 || table[1] == kAgentConfigEntry)) {
        return std::nullopt;
      }
      if (servers && table.size() == 2 && table[1] == kAgentConfigEntry) {
        if (out.last > 0) {
          return std::nullopt;
        }
        out.first = i;
        out.last = i + 1;
        while (out.last < all->size() && !(*all)[out.last].header) {
          ++out.last;
        }
      }
      continue;
    }
    std::vector<std::string> path = table;
    path.insert(path.end(), one.name.begin(), one.name.end());
    if (path[0] == "mcp_servers" &&
        ((table.empty() && (path.size() == 1 || path[1] == kAgentConfigEntry)) ||
         (table.size() == 1 && path.size() > 1 && path[1] == kAgentConfigEntry))) {
      return std::nullopt;
    }
  }
  out.all = std::move(*all);
  return out;
}

bool IsTomlKey(const Statement& one, std::string_view key) {
  return !one.header && one.name.size() == 1 && one.name[0] == key;
}

std::string TomlEntry(std::string_view command, std::string_view line) {
  return base::StrCat({"command = ", Quoted(command), line, "args = [\"mcp\"]", line});
}

// Rio's tables, its own and those under it, taken out: every range of the text from a header to the next one.
std::string WithoutTomlRio(std::string_view text, const std::vector<Statement>& all) {
  std::string out;
  size_t kept = 0;
  for (size_t i = 0; i < all.size(); ++i) {
    const Statement& one = all[i];
    if (!one.header || one.name.size() < 2 || one.name[0] != "mcp_servers" || one.name[1] != kAgentConfigEntry) {
      continue;
    }
    // Comments before the next table are that table's.
    size_t end = one.end;
    while (i + 1 < all.size() && !all[i + 1].header) {
      end = all[++i].end;
    }
    // One blank line between tables goes with it.
    const size_t blank = SkipSpace(text, end);
    size_t next = text.rfind('\n', blank == 0 ? 0 : blank - 1);
    next = next == std::string_view::npos || next + 1 < end ? end : next + 1;
    out += text.substr(kept, one.start - kept);
    kept = blank >= text.size() ? text.size() : next;
  }
  out += text.substr(kept);
  // Rio put a blank line before its table: with nothing after it, that goes too.
  if (kept >= text.size() && kept > 0) {
    const std::string_view line = NewLine(text);
    while (out.ends_with(base::StrCat({line, line}))) {
      out.resize(out.size() - line.size());
    }
  }
  return out;
}

base::expected<std::string, std::string> Text(std::string text) {
  return base::ok(std::move(text));
}

}  // namespace

AgentConfigState AgentConfigStateOf(const AgentConfigFile& file, std::string_view text, std::string_view command) {
  if (IsBlank(text)) {
    return AgentConfigState::kAbsent;
  }
  if (file.format == AgentConfigFormat::kJson) {
    std::optional<Found> found = ReadJson(file, text);
    if (!found) {
      return AgentConfigState::kUnreadable;
    }
    if (!found->entry) {
      return AgentConfigState::kAbsent;
    }
    const base::DictValue* entry = found->root.FindDict(file.key)->FindDict(kAgentConfigEntry);
    const std::string* runs = entry ? entry->FindString("command") : nullptr;
    const base::ListValue* args = entry ? entry->FindList("args") : nullptr;
    return runs && *runs == command && args && *args == base::ListValue().Append("mcp") ? AgentConfigState::kAdded
                                                                                        : AgentConfigState::kOther;
  }
  std::optional<TomlRio> toml = ReadTomlRio(text);
  if (!toml) {
    return AgentConfigState::kUnreadable;
  }
  if (toml->last == 0) {
    return AgentConfigState::kAbsent;
  }
  bool runs = false;
  bool args = false;
  for (size_t i = toml->first + 1; i < toml->last; ++i) {
    const Statement& one = toml->all[i];
    // Both are JSON too when they are written the plain way.
    const std::optional<base::Value> value = base::JSONReader::Read(one.value, base::JSON_PARSE_RFC);
    runs |= IsTomlKey(one, "command") && value && value->is_string() && value->GetString() == command;
    args |= IsTomlKey(one, "args") && value && value->is_list() && value->GetList() == base::ListValue().Append("mcp");
  }
  return runs && args ? AgentConfigState::kAdded : AgentConfigState::kOther;
}

base::expected<std::string, std::string> AgentConfigWithRio(const AgentConfigFile& file,
                                                            std::string_view text,
                                                            std::string_view command) {
  const std::string_view line = NewLine(text);
  if (file.format == AgentConfigFormat::kToml) {
    if (IsBlank(text)) {
      return Text(base::StrCat({"[mcp_servers.", kAgentConfigEntry, "]", line, TomlEntry(command, line)}));
    }
    std::optional<TomlRio> toml = ReadTomlRio(text);
    if (!toml) {
      return base::unexpected(kNotSafe);
    }
    if (toml->last == 0) {
      return Text(base::StrCat({text, text.ends_with('\n') ? "" : line, line, "[mcp_servers.", kAgentConfigEntry, "]",
                                line, TomlEntry(command, line)}));
    }
    // Its command and arguments change; an environment or a timeout stays.
    const size_t head = toml->all[toml->first].end;
    std::string out = base::StrCat({text.substr(0, head), text.substr(0, head).ends_with('\n') ? "" : line,
                                    TomlEntry(command, line)});
    size_t kept = head;
    for (size_t i = toml->first + 1; i < toml->last; ++i) {
      const Statement& one = toml->all[i];
      if (IsTomlKey(one, "command") || IsTomlKey(one, "args")) {
        out += text.substr(kept, one.start - kept);
        kept = one.end;
      }
    }
    out += text.substr(kept);
    return Text(std::move(out));
  }
  if (IsBlank(text)) {
    text = "{\n}\n";
  }
  std::optional<Found> found = ReadJson(file, text);
  if (!found) {
    return base::unexpected(kNotSafe);
  }
  const std::string step = StepOf(text, found->top);
  // A file on one line stays on one.
  const bool lines = text.substr(found->top.open, found->top.close - found->top.open).find('\n') != std::string_view::npos;
  const std::optional<std::string> top_indent = lines ? std::optional<std::string>("") : std::nullopt;
  const std::optional<std::string> servers_indent = lines ? std::optional<std::string>(step) : std::nullopt;
  const std::optional<std::string> entry_indent =
      lines ? std::optional<std::string>(base::StrCat({step, step})) : std::nullopt;
  std::string out;
  if (found->entry) {
    const base::DictValue* old = found->root.FindDict(file.key)->FindDict(kAgentConfigEntry);
    std::optional<std::string> indent = IndentAt(text, found->entry->start);
    out = base::StrCat({text.substr(0, found->entry->value), EntryText(Entry(file, command, old), indent, step, line),
                        text.substr(found->entry->end)});
  } else if (found->servers) {
    // As the servers already there stand, whatever the rest of the file does.
    std::optional<std::string> indent = servers_indent;
    std::optional<std::string> inner = entry_indent;
    if (!found->servers->members.empty()) {
      inner = IndentAt(text, found->servers->members.back().start);
      indent = inner ? std::optional<std::string>(inner->ends_with(step) ? inner->substr(0, inner->size() - step.size())
                                                                         : std::string())
                     : std::nullopt;
    }
    const std::string member =
        base::StrCat({Quoted(kAgentConfigEntry), ": ", EntryText(Entry(file, command, nullptr), inner, step, line)});
    out = Insert(text, *found->servers, member, indent, inner && indent ? std::string_view(*inner).substr(indent->size()) : "",
                 line);
  } else {
    const std::string entry = base::StrCat(
        {Quoted(kAgentConfigEntry), ": ", EntryText(Entry(file, command, nullptr), entry_indent, step, line)});
    const std::string member = base::StrCat(
        {Quoted(file.key), ": {", lines ? base::StrCat({line, step, step}) : "", entry, lines ? base::StrCat({line, step}) : "",
         "}"});
    out = Insert(text, found->top, member, top_indent, step, line);
  }
  if (!OnlyRioDiffers(file, std::move(found->root), out) ||
      AgentConfigStateOf(file, out, command) != AgentConfigState::kAdded) {
    return base::unexpected(kNotSafe);
  }
  return Text(std::move(out));
}

base::expected<std::string, std::string> AgentConfigWithoutRio(const AgentConfigFile& file, std::string_view text) {
  if (file.format == AgentConfigFormat::kToml) {
    std::optional<TomlRio> toml = ReadTomlRio(text);
    if (!toml) {
      return base::unexpected(kNotSafe);
    }
    return Text(toml->last == 0 ? std::string(text) : WithoutTomlRio(text, toml->all));
  }
  if (IsBlank(text)) {
    return Text(std::string(text));
  }
  std::optional<Found> found = ReadJson(file, text);
  if (!found) {
    return base::unexpected(kNotSafe);
  }
  if (!found->entry) {
    return Text(std::string(text));
  }
  const std::vector<Member>& members = found->servers->members;
  size_t from = found->servers->open + 1;
  size_t to = found->servers->close;
  for (size_t i = 0; i < members.size() && members.size() > 1; ++i) {
    if (members[i].start == found->entry->start) {
      // With the comma and the spaces after it, or, the last one, those before it.
      from = i + 1 < members.size() ? members[i].start : members[i - 1].end;
      to = i + 1 < members.size() ? members[i + 1].start : members[i].end;
    }
  }
  std::string out = base::StrCat({text.substr(0, from), text.substr(to)});
  if (!OnlyRioDiffers(file, std::move(found->root), out) ||
      AgentConfigStateOf(file, out, "") != AgentConfigState::kAbsent) {
    return base::unexpected(kNotSafe);
  }
  return Text(std::move(out));
}

AgentConfigChange AgentConfigDiff(std::string_view before, std::string_view after) {
  const std::vector<std::string_view> old_lines =
      base::SplitStringPiece(before, "\n", base::KEEP_WHITESPACE, base::SPLIT_WANT_ALL);
  const std::vector<std::string_view> new_lines =
      base::SplitStringPiece(after, "\n", base::KEEP_WHITESPACE, base::SPLIT_WANT_ALL);
  const size_t shorter = std::min(old_lines.size(), new_lines.size());
  size_t head = 0;
  while (head < shorter && old_lines[head] == new_lines[head]) {
    ++head;
  }
  size_t tail = 0;
  while (tail < shorter - head && old_lines[old_lines.size() - 1 - tail] == new_lines[new_lines.size() - 1 - tail]) {
    ++tail;
  }
  auto between = [&](const std::vector<std::string_view>& lines) {
    std::string out;
    for (size_t i = head; i < lines.size() - tail; ++i) {
      base::StrAppend(&out, {i > head ? "\n" : "", base::TrimString(lines[i], "\r", base::TRIM_TRAILING)});
    }
    return out;
  };
  AgentConfigChange change{static_cast<int>(head) + 1, between(old_lines), between(new_lines)};
  // A file on one line: only what changed in it.
  if (std::ranges::any_of(base::SplitStringPiece(change.removed, "\n", base::KEEP_WHITESPACE, base::SPLIT_WANT_ALL),
                          [](std::string_view one) { return one.size() > 400; })) {
    const std::string_view old_text = change.removed;
    const std::string_view new_text = change.added;
    const size_t most = std::min(old_text.size(), new_text.size());
    size_t from = 0;
    while (from < most && old_text[from] == new_text[from]) {
      ++from;
    }
    size_t to = 0;
    while (to < most - from && old_text[old_text.size() - 1 - to] == new_text[new_text.size() - 1 - to]) {
      ++to;
    }
    std::string removed(old_text.substr(from, old_text.size() - to - from));
    std::string added(new_text.substr(from, new_text.size() - to - from));
    change.removed = std::move(removed);
    change.added = std::move(added);
  }
  return change;
}

}  // namespace clu
