// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/agent/clu_agent_text.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <utility>

#include "base/i18n/case_conversion.h"
#include "base/json/json_writer.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"

namespace clu {
namespace {

constexpr std::string_view kHidden = "[hidden]";

// The characters tokens are made of. No '/' or '=', which come between them.
bool TokenChar(char c) {
  return base::IsAsciiAlphaNumeric(c) || c == '_' || c == '-' || c == '.' || c == '+' || c == '~' || c == '%';
}

bool LooksRandom(std::string_view run) {
  constexpr auto kPrefixes =
      std::to_array<std::string_view>({"sk-", "sk_", "pk_", "rk_", "ghp_", "gho_", "ghs_", "github_pat_", "glpat-", "xoxb-",
                                       "xoxp-", "AKIA", "ASIA", "AIza", "ya29.", "npm_", "whsec_"});
  for (std::string_view prefix : kPrefixes) {
    if (run.starts_with(prefix) && run.size() >= prefix.size() + 12) {
      return true;
    }
  }
  if (run.starts_with("eyJ") && run.size() > 20) {
    return true;
  }
  // A part of 24 letters and digits mixed, or a long run of mixed case with many digits: base64url breaks its parts up.
  size_t part = 0;
  bool letter = false;
  bool digit = false;
  size_t digits = 0;
  bool upper = false;
  bool lower = false;
  for (char c : run) {
    if (!base::IsAsciiAlphaNumeric(c)) {
      part = 0;
      letter = digit = false;
      continue;
    }
    ++part;
    const bool is_digit = base::IsAsciiDigit(c);
    digit |= is_digit;
    letter |= !is_digit;
    digits += is_digit;
    upper |= base::IsAsciiUpper(c);
    lower |= base::IsAsciiLower(c);
    if (part >= 24 && letter && digit) {
      return true;
    }
  }
  return run.size() >= 40 && digits >= 5 && upper && lower;
}

std::u16string Folded(std::string_view text) {
  return base::i18n::FoldCase(base::UTF8ToUTF16(text));
}

std::optional<size_t> Whole(const base::DictValue& args, std::string_view key) {
  const std::optional<double> number = args.FindDouble(key);
  return number && *number >= 0 && *number <= 1e9 && *number == std::floor(*number)
             ? std::optional<size_t>(static_cast<size_t>(*number))
             : std::nullopt;
}

}  // namespace

bool IsAgentSecretName(std::string_view name) {
  constexpr auto kParts = std::to_array<std::string_view>(
      {"password", "passwd", "passphrase", "pwd", "secret", "token", "apikey", "accesskey", "auth", "credential",
       "session", "cookie", "csrf", "xsrf", "signature", "jwt", "otp", "ssn", "cardnumber", "cvc", "cvv"});
  constexpr auto kWhole =
      std::to_array<std::string_view>({"sig", "sid", "key", "code", "pin", "state", "ticket", "nonce", "pass"});
  std::string plain;
  for (char c : name) {
    if (base::IsAsciiAlphaNumeric(c)) {
      plain.push_back(base::ToLowerASCII(c));
    }
  }
  for (std::string_view part : kParts) {
    // "author" is no secret.
    if (plain.find(part) != std::string::npos && !(part == "auth" && plain.starts_with("author") && plain.size() <= 8)) {
      return true;
    }
  }
  return std::ranges::find(kWhole, plain) != kWhole.end() || plain.ends_with("key");
}

std::string HideAgentSecrets(std::string_view text) {
  std::string out;
  // The last word, and whether what follows is its value: after ':' or '=' (quotes and spaces between).
  std::string_view word;
  bool value = false;
  size_t i = 0;
  while (i < text.size()) {
    if (!TokenChar(text[i])) {
      const char c = text[i];
      if (c == ':' || c == '=') {
        // In running text "code: 404" and "key: 3" are what an agent came to read; in an address they are secrets.
        value = !word.empty() && IsAgentSecretName(word) && !base::EqualsCaseInsensitiveASCII(word, "code") &&
                !base::EqualsCaseInsensitiveASCII(word, "state") && !base::EqualsCaseInsensitiveASCII(word, "key");
      } else if (c != ' ' && c != '"' && c != '\'' && c != '\\') {
        value = false;
        word = {};
      }
      out.push_back(c);
      ++i;
      continue;
    }
    const size_t start = i;
    while (i < text.size() && TokenChar(text[i])) {
      ++i;
    }
    std::string_view run = text.substr(start, i - start);
    if (value && (base::EqualsCaseInsensitiveASCII(run, "bearer") || base::EqualsCaseInsensitiveASCII(run, "basic"))) {
      // Authorization: Bearer x. The next run is the secret.
      base::StrAppend(&out, {run});
      continue;
    }
    if (value || LooksRandom(run) || base::EqualsCaseInsensitiveASCII(word, "bearer")) {
      // A secret can hold characters tokens don't ("p@ss/word"): it ends at a space, a quote or a separator.
      while (value && i < text.size() && std::string_view(" \"'\n\r\t,;&}])>").find(text[i]) == std::string_view::npos) {
        ++i;
      }
      base::StrAppend(&out, {kHidden});
      word = {};
      value = false;
      continue;
    }
    base::StrAppend(&out, {run});
    word = run;
  }
  return out;
}

std::string AgentUrlText(const GURL& url, size_t max) {
  if (!url.is_valid()) {
    return "(not an address)";
  }
  if (!url.SchemeIsHTTPOrHTTPS() && !url.SchemeIsWSOrWSS()) {
    return base::StrCat({url.scheme(), ":..."});
  }
  std::string out = base::StrCat({url.scheme(), "://", url.host()});
  if (url.has_port()) {
    base::StrAppend(&out, {":", url.port()});
  }
  const std::string_view path = url.path();
  for (std::string_view part : base::SplitStringPiece(path.starts_with('/') ? path.substr(1) : path, "/",
                                                      base::KEEP_WHITESPACE, base::SPLIT_WANT_ALL)) {
    base::StrAppend(&out, {"/", LooksRandom(part) ? kHidden : part});
  }
  if (path == "/") {
    out += "/";
  }
  if (url.has_query()) {
    std::string_view before = "?";
    for (std::string_view pair :
         base::SplitStringPiece(url.query(), "&", base::KEEP_WHITESPACE, base::SPLIT_WANT_NONEMPTY)) {
      const size_t equals = pair.find('=');
      const std::string_view name = pair.substr(0, equals);
      const std::string_view value = equals == std::string_view::npos ? std::string_view() : pair.substr(equals + 1);
      base::StrAppend(&out, {before, LooksRandom(name) ? kHidden : name});
      if (equals != std::string_view::npos) {
        base::StrAppend(&out, {"=", !value.empty() && (IsAgentSecretName(name) || LooksRandom(value)) ? kHidden : value});
      }
      before = "&";
    }
  }
  if (out.size() > max) {
    out = base::StrCat({base::TruncateUTF8ToByteSize(out, max), "..."});
  }
  return out;
}

std::string AgentDownloadText(const GURL& url, std::string_view name, const GURL& page) {
  std::string text = "download ";
  text += url.SchemeIsHTTPOrHTTPS() ? AgentUrlText(url, 200) : std::string("a file the page made");
  if (!name.empty()) {
    std::string quoted;
    base::JSONWriter::Write(base::Value(TruncateAgentText(name, 80)), &quoted);
    base::StrAppend(&text, {" as ", quoted});
  }
  if (page.has_host()) {
    base::StrAppend(&text, {" on ", TruncateAgentText(page.host(), 253)});
  }
  return text;
}

std::string AgentStateText(std::string_view state) {
  constexpr std::string_view kTo = "-> ";
  const size_t at = state.find(kTo);
  if (at == std::string_view::npos) {
    return TruncateAgentText(state, 600);
  }
  return base::StrCat({TruncateAgentText(state.substr(0, at), 200), kTo, AgentUrlText(GURL(state.substr(at + kTo.size())))});
}

AgentLine::AgentLine() = default;
AgentLine::AgentLine(const AgentLine&) = default;
AgentLine& AgentLine::operator=(const AgentLine&) = default;
AgentLine::~AgentLine() = default;

std::string AgentLineText(const AgentLine& line) {
  std::string name;
  base::JSONWriter::Write(base::Value(line.name), &name);
  return base::StrCat({line.ref, line.ref.empty() ? "" : " ", line.role, " ", name, line.state.empty() ? "" : " ", line.state});
}

base::expected<AgentSnapshotArgs, std::string> ParseAgentSnapshotArgs(const base::DictValue& args) {
  AgentSnapshotArgs out;
  auto text = [&](std::string_view key, std::string* into) {
    if (const std::string* value = args.FindString(key)) {
      *into = *value;
    }
  };
  text("ref", &out.ref);
  text("query", &out.query);
  text("role", &out.role);
  out.visible = args.FindBool("visible").value_or(false);
  out.urls = args.FindBool("urls").value_or(false);
  if (args.contains("offset")) {
    const std::optional<size_t> offset = Whole(args, "offset");
    if (!offset) {
      return base::unexpected("snapshot's offset is a whole number, 0 or more");
    }
    out.offset = *offset;
  }
  if (args.contains("limit")) {
    const std::optional<size_t> limit = Whole(args, "limit");
    if (!limit || *limit == 0) {
      return base::unexpected("snapshot's limit is a whole number, 1 or more");
    }
    out.limit = std::min<size_t>(*limit, 1500);
  }
  if (out.query.size() > 200) {
    return base::unexpected("snapshot's query is text, at most 200 characters");
  }
  return out;
}

std::string AgentSnapshotAnswer(const std::vector<AgentLine>& lines,
                                const std::set<std::string>& shown,
                                bool cut,
                                const AgentSnapshotArgs& args) {
  const std::u16string query = Folded(args.query);
  std::string out;
  size_t matched = 0;
  for (const AgentLine& line : lines) {
    if (!shown.contains(line.ref) || (!args.role.empty() && !base::EqualsCaseInsensitiveASCII(line.role, args.role))) {
      continue;
    }
    const std::string text = AgentLineText(line);
    if (!query.empty() && Folded(text).find(query) == std::u16string::npos) {
      continue;
    }
    if (matched >= args.offset && matched - args.offset < args.limit) {
      base::StrAppend(&out, {text, "\n"});
    }
    ++matched;
  }
  const bool narrowed = !args.query.empty() || !args.role.empty() || args.visible || !args.ref.empty();
  if (!matched) {
    return narrowed ? base::StrCat({"Nothing matches among the page's ", base::NumberToString(lines.size()), " controls"})
                    : std::string("Nothing to click on this page");
  }
  if (args.offset >= matched) {
    return base::StrCat({"Nothing at offset ", base::NumberToString(args.offset), ". There are ",
                         base::NumberToString(matched), " lines."});
  }
  if (args.offset + args.limit < matched) {
    base::StrAppend(&out, {"[", base::NumberToString(args.offset + args.limit), " of ", base::NumberToString(matched),
                           ". Go on with offset ", base::NumberToString(args.offset + args.limit), ".]\n"});
  }
  if (cut) {
    base::StrAppend(&out, {"[The page has more than the ", base::NumberToString(lines.size()), " controls Rio looks at.]\n"});
  }
  return out;
}

AgentFrame::AgentFrame() = default;
AgentFrame::AgentFrame(AgentFrame&&) = default;
AgentFrame& AgentFrame::operator=(AgentFrame&&) = default;
AgentFrame::~AgentFrame() = default;

namespace {

std::string FrameHead(const AgentFrame& frame) {
  return frame.number ? base::StrCat({"[In a frame from ", frame.host, "]\n"})
                      : base::StrCat({"[In a frame from ", frame.host, ", to read only. To act there, open ",
                                      frame.address, " or use handoff.]\n"});
}

}  // namespace

std::string AgentFramesSnapshot(const std::vector<AgentFrame>& frames, const AgentSnapshotArgs& args) {
  if (!args.ref.empty() || args.offset > 0) {
    return std::string();
  }
  const std::u16string query = Folded(args.query);
  std::string out;
  for (const AgentFrame& frame : frames) {
    std::string lines;
    size_t matched = 0;
    for (AgentLine line : frame.lines) {
      if (!args.role.empty() && !base::EqualsCaseInsensitiveASCII(line.role, args.role)) {
        continue;
      }
      if (!frame.number) {
        line.ref.clear();
      }
      const std::string text = AgentLineText(line);
      if (!query.empty() && Folded(text).find(query) == std::u16string::npos) {
        continue;
      }
      if (++matched <= args.limit) {
        base::StrAppend(&lines, {text, "\n"});
      }
    }
    if (args.visible) {
      // Where the frame is on the screen isn't known here.
      base::StrAppend(&out, {"[A frame from ", frame.host, " is left out of visible.]\n"});
    } else if (!frame.answered) {
      base::StrAppend(&out, {"[A frame from ", frame.host, " did not answer.]\n"});
    } else if (matched) {
      base::StrAppend(&out, {FrameHead(frame), lines});
      if (matched > args.limit || frame.cut) {
        base::StrAppend(&out, {"[That frame has more. Narrow it with query or role.]\n"});
      }
    }
  }
  return out;
}

std::string AgentTextWithFrames(std::string text, const std::vector<AgentFrame>& frames) {
  for (const AgentFrame& frame : frames) {
    if (frame.text.empty()) {
      continue;
    }
    const std::string mention = base::StrCat({"(frame from ", frame.host, ", not read)"});
    if (const size_t at = text.find(mention); at != std::string::npos) {
      text.replace(at, mention.size(), base::StrCat({"(frame from ", frame.host, ", read below)"}));
    }
    base::StrAppend(&text, {text.empty() ? "" : "\n", FrameHead(frame), frame.text});
  }
  return text;
}

std::string AgentChanges(const std::vector<AgentLine>& before, const std::vector<AgentLine>& after, size_t max) {
  std::map<std::string_view, const AgentLine*> old;
  for (const AgentLine& line : before) {
    old.emplace(line.ref, &line);
  }
  std::vector<std::string> out;
  for (const AgentLine& line : after) {
    auto it = old.find(line.ref);
    if (it == old.end()) {
      out.push_back(base::StrCat({"+ ", AgentLineText(line)}));
      continue;
    }
    if (*it->second != line) {
      out.push_back(base::StrCat({"~ ", AgentLineText(line)}));
    }
    old.erase(it);
  }
  for (const AgentLine& line : before) {
    if (old.contains(line.ref)) {
      out.push_back(base::StrCat({"- ", AgentLineText(line)}));
    }
  }
  if (out.empty()) {
    return "Nothing on the page changed that Rio can see.";
  }
  const size_t more = out.size() > max ? out.size() - max : 0;
  out.resize(out.size() - more);
  std::string text = base::StrCat({"Changed (+ new, ~ different, - gone):\n", base::JoinString(out, "\n")});
  if (more) {
    base::StrAppend(&text, {"\n[", base::NumberToString(more), " more. Take a snapshot.]"});
  }
  return text;
}

}  // namespace clu
