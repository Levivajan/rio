// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/agent/clu_agent_rules.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <set>
#include <utility>

#include "base/base64.h"
#include "base/i18n/case_conversion.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "net/base/registry_controlled_domains/registry_controlled_domain.h"

namespace clu {
namespace {

// Path words of checkout and sign-in pages.
constexpr auto kPurchaseWords = std::to_array<std::string_view>({"checkout", "/cart", "/payment", "/billing", "/buy", "/order"});
constexpr auto kSignInWords = std::to_array<std::string_view>({"/login", "/signin", "/sign-in", "/sign_in", "/auth", "/oauth", "/sso", "/password"});
// Hosts of banking and payment sites, matched on the registrable domain, plus words in the host.
constexpr auto kBankDomains = std::to_array<std::string_view>(
    {"paypal.com", "chase.com", "bankofamerica.com", "wellsfargo.com", "citi.com", "capitalone.com", "usbank.com",
     "americanexpress.com", "schwab.com", "fidelity.com", "vanguard.com", "hsbc.com", "barclays.co.uk", "revolut.com",
     "wise.com", "venmo.com", "coinbase.com", "stripe.com"});
constexpr auto kBankHostWords = std::to_array<std::string_view>({"bank", "banking", "pay."});
// Registrable domains of payment providers whose frames hold card fields.
constexpr auto kPaymentFrameDomains = std::to_array<std::string_view>(
    {"stripe.com", "stripe.network", "paypal.com", "paypalobjects.com", "braintreegateway.com", "braintree-api.com",
     "adyen.com", "squareup.com", "squarecdn.com", "klarna.com", "checkout.com", "affirm.com", "afterpay.com",
     "razorpay.com", "mollie.com", "authorize.net", "recurly.com", "chargebee.com", "paddle.com", "shopify.com"});
// Words and phrases of a label that buys, matched on whole lowercase words.
constexpr auto kPurchaseLabelWords =
    std::to_array<std::string_view>({"buy", "pay", "purchase", "checkout", "subscribe", "donate", "order"});
constexpr auto kPurchaseLabelPhrases =
    std::to_array<std::string_view>({"check out", "place order", "complete order", "submit order", "confirm order"});

// The label's ASCII words, lowercase, joined by one space.
std::string LabelWords(std::string_view label) {
  std::string out;
  bool gap = true;
  for (char c : label) {
    if (base::IsAsciiAlpha(c)) {
      if (gap && !out.empty()) {
        out.push_back(' ');
      }
      out.push_back(base::ToLowerASCII(c));
      gap = false;
    } else {
      gap = true;
    }
  }
  return out;
}

bool ContainsAny(std::string_view text, base::span<const std::string_view> words) {
  for (std::string_view w : words) {
    if (text.find(w) != std::string_view::npos) {
      return true;
    }
  }
  return false;
}

// A whole number of at least zero from a JSON number; 20000.0 counts, 1.5 and -1 don't.
std::optional<size_t> WholeNumber(const base::Value& value) {
  if (!value.is_int() && !value.is_double()) {
    return std::nullopt;
  }
  const double number = value.GetDouble();
  // Past 2^53 a double no longer holds whole numbers.
  if (number < 0 || number > 9007199254740992.0 || number != std::floor(number)) {
    return std::nullopt;
  }
  return static_cast<size_t>(number);
}

// The blocks of `text` that hold `find`, ignoring case, and how many blocks there are in all.
std::u16string MatchingBlocks(std::u16string_view text, std::u16string_view find, size_t* blocks) {
  const std::u16string folded = base::i18n::FoldCase(find);
  std::u16string out;
  *blocks = 0;
  for (std::u16string_view block :
       base::SplitStringPiece(text, u"\n", base::KEEP_WHITESPACE, base::SPLIT_WANT_NONEMPTY)) {
    ++*blocks;
    if (base::i18n::FoldCase(block).find(folded) != std::u16string::npos) {
      base::StrAppend(&out, {block, u"\n"});
    }
  }
  return out;
}

// "Shift+Tab" as its held keys and its key ("Tab"); `held` stays 0 for a key alone. "+" and "Shift++" are the plus key.
std::string_view SplitKey(std::string_view key, int* held) {
  struct Modifier {
    std::string_view prefix;
    int bit;
  };
  constexpr auto kModifiers = std::to_array<Modifier>({{"Shift+", kAgentShift},
                                                       {"Control+", kAgentControl},
                                                       {"Ctrl+", kAgentControl},
                                                       {"Alt+", kAgentAlt},
                                                       {"Option+", kAgentAlt},
                                                       {"Meta+", kAgentMeta},
                                                       {"Cmd+", kAgentMeta},
                                                       {"Command+", kAgentMeta}});
  *held = 0;
  for (bool found = true; found;) {
    found = false;
    for (const Modifier& modifier : kModifiers) {
      if (key.size() > modifier.prefix.size() &&
          base::EqualsCaseInsensitiveASCII(key.substr(0, modifier.prefix.size()), modifier.prefix)) {
        *held |= modifier.bit;
        key.remove_prefix(modifier.prefix.size());
        found = true;
      }
    }
  }
  return key;
}

// The action presses Enter: press's key, whatever is held with it, or a new line in type's text.
bool SendsEnter(std::string_view tool, std::string_view key) {
  int held = 0;
  return (tool == "press" && SplitKey(key, &held) == "Enter") ||
         (tool == "type" && key.find('\n') != std::string_view::npos);
}

// "Name" (e2), or e2 for one with no name.
std::string Named(const AgentTargetFacts* target, std::string_view ref) {
  return target && !target->label.empty()
             ? base::StrCat({"\"", TruncateAgentText(target->label, 80), "\" (", ref, ")"})
             : std::string(ref);
}

}  // namespace

AgentPageFacts::AgentPageFacts() = default;
AgentPageFacts::AgentPageFacts(const AgentPageFacts&) = default;
AgentPageFacts& AgentPageFacts::operator=(const AgentPageFacts&) = default;
AgentPageFacts::~AgentPageFacts() = default;

void AddAgentFrameFacts(AgentPageFacts& page, const AgentPageFacts& frame) {
  page.password_field |= frame.password_field;
  page.payment_field |= frame.payment_field;
  for (const std::string& host : frame.frame_hosts) {
    if (!std::ranges::contains(page.frame_hosts, host)) {
      page.frame_hosts.push_back(host);
    }
  }
}

AgentTargetFacts::AgentTargetFacts() = default;
AgentTargetFacts::AgentTargetFacts(const AgentTargetFacts&) = default;
AgentTargetFacts& AgentTargetFacts::operator=(const AgentTargetFacts&) = default;
AgentTargetFacts::~AgentTargetFacts() = default;

AgentAction::AgentAction() = default;
AgentAction::AgentAction(const AgentAction&) = default;
AgentAction& AgentAction::operator=(const AgentAction&) = default;
AgentAction::~AgentAction() = default;

AgentCall::AgentCall() = default;
AgentCall::AgentCall(AgentCall&&) = default;
AgentCall& AgentCall::operator=(AgentCall&&) = default;
AgentCall::~AgentCall() = default;

std::string_view AgentPauseName(AgentPause pause) {
  switch (pause) {
    case AgentPause::kPurchase:
      return "purchase";
    case AgentPause::kSignIn:
      return "sign-in";
    case AgentPause::kBank:
      return "bank";
    case AgentPause::kUpload:
      return "upload";
    case AgentPause::kDownload:
      return "download";
    case AgentPause::kHandoff:
      return "handoff";
    case AgentPause::kNone:
      return "";
  }
  return "";
}

bool IsPaymentFrameHost(std::string_view host) {
  if (host.empty() || host.size() > 253) {
    return false;
  }
  const GURL url(base::StrCat({"https://", base::ToLowerASCII(host), "/"}));
  if (!url.is_valid()) {
    return false;
  }
  if (url.host() == "pay.google.com" || url.host().starts_with("pay.")) {
    return true;
  }
  const std::string domain = net::registry_controlled_domains::GetDomainAndRegistry(
      url, net::registry_controlled_domains::INCLUDE_PRIVATE_REGISTRIES);
  for (std::string_view provider : kPaymentFrameDomains) {
    if (domain == provider) {
      return true;
    }
  }
  return false;
}

bool IsPurchaseLabel(std::string_view label) {
  const std::string words = base::StrCat({" ", LabelWords(label.substr(0, 200)), " "});
  for (std::string_view word : kPurchaseLabelWords) {
    if (words.find(base::StrCat({" ", word, " "})) != std::string::npos) {
      return true;
    }
  }
  for (std::string_view phrase : kPurchaseLabelPhrases) {
    if (words.find(base::StrCat({" ", phrase, " "})) != std::string::npos) {
      return true;
    }
  }
  return false;
}

std::optional<AgentTargetFacts> AgentTargetFactsFrom(const base::ListValue& facts) {
  if (facts.size() != 7 || !facts[0].is_string() || !facts[1].is_bool() || !facts[2].is_bool() ||
      !facts[3].is_bool() || !facts[4].is_string() || !facts[5].is_bool() || !facts[6].is_string()) {
    return std::nullopt;
  }
  AgentTargetFacts target;
  target.label = TruncateAgentText(facts[0].GetString(), 200);
  target.submit = facts[1].GetBool();
  target.form_password = facts[2].GetBool();
  target.form_payment = facts[3].GetBool();
  target.form_action = TruncateAgentText(facts[4].GetString(), 500);
  target.implicit_submit = facts[5].GetBool();
  target.submit_label = TruncateAgentText(facts[6].GetString(), 200);
  return target;
}

AgentPause ClassifyAgentAction(const GURL& url, const AgentPageFacts& page, const AgentTargetFacts* target) {
  const AgentPause by_page = ClassifyAgentPage(url, page);
  if (by_page != AgentPause::kNone || !target) {
    return by_page;
  }
  if (target->form_payment || IsPurchaseLabel(target->label)) {
    return AgentPause::kPurchase;
  }
  if (target->form_password) {
    return AgentPause::kSignIn;
  }
  if (target->submit && !target->form_action.empty()) {
    const GURL action = url.is_valid() ? url.Resolve(target->form_action) : GURL(target->form_action);
    if (action.is_valid() && action.SchemeIsHTTPOrHTTPS()) {
      const std::string path = base::ToLowerASCII(action.path());
      if (ContainsAny(path, kPurchaseWords)) {
        return AgentPause::kPurchase;
      }
      if (ContainsAny(path, kSignInWords)) {
        return AgentPause::kSignIn;
      }
    }
  }
  return AgentPause::kNone;
}

AgentTargetFacts AgentEffectiveTarget(const AgentTargetFacts& target, std::string_view tool, std::string_view key) {
  AgentTargetFacts out = target;
  if (target.implicit_submit && SendsEnter(tool, key)) {
    out.submit = true;
    out.label = target.submit_label;
  }
  return out;
}

std::string AgentActionText(std::string_view tool,
                            std::string_view ref,
                            std::string_view key,
                            const AgentTargetFacts* target,
                            const GURL& url) {
  std::string text(tool);
  if (tool == "press") {
    base::StrAppend(&text, {" ", key, " in"});
  }
  if (target && !target->label.empty()) {
    base::StrAppend(&text, {" \"", TruncateAgentText(target->label, 80), "\" (", ref, ")"});
  } else {
    base::StrAppend(&text, {" ", ref});
  }
  if (target && target->implicit_submit && SendsEnter(tool, key)) {
    // The card names what Enter really does: Chromium clicks the form's default button.
    base::StrAppend(&text, {", which submits "});
    if (target->submit_label.empty()) {
      text += "its form";
    } else {
      base::StrAppend(&text, {"\"", TruncateAgentText(target->submit_label, 80), "\""});
    }
    const GURL action = target->form_action.empty() ? GURL()
                        : url.is_valid()            ? url.Resolve(target->form_action)
                                                    : GURL(target->form_action);
    if (action.is_valid() && action.has_host() && action.host() != url.host()) {
      base::StrAppend(&text, {" to ", TruncateAgentText(action.host(), 253), ","});
    }
  }
  if (url.is_valid() && url.has_host()) {
    base::StrAppend(&text, {" on ", TruncateAgentText(url.host(), 253)});
  }
  return text;
}

std::string AgentActionText(const AgentAction& action,
                            const AgentTargetFacts* target,
                            const AgentTargetFacts* to,
                            const GURL& url) {
  if (action.tool == "press" || action.tool == "fill" || (action.tool == "type" && SendsEnter("type", action.text)) ||
      (action.tool == "click" && action.button.empty() && action.count == 1)) {
    return AgentActionText(action.tool, action.ref, action.text, target, url);
  }
  const std::string name = Named(target, action.ref);
  std::string text;
  if (action.tool == "click") {
    text = base::StrCat({action.count == 2   ? "double-click "
                         : action.count == 3 ? "triple-click "
                         : action.button.empty() ? "click "
                                                 : base::StrCat({action.button, "-click "}),
                         name});
  } else if (action.tool == "type") {
    text = base::StrCat({"type in ", name});
  } else if (action.tool == "select") {
    text = base::StrCat({"choose \"", TruncateAgentText(action.text, 80), "\" in ", name});
  } else if (action.tool == "scroll") {
    text = action.ref.empty()    ? base::StrCat({"scroll ", action.text})
           : action.text.empty() ? base::StrCat({"scroll to ", name})
                                 : base::StrCat({"scroll ", action.text, " in ", name});
  } else if (action.tool == "drag") {
    text = base::StrCat({"drag ", name});
    if (!action.to.empty()) {
      base::StrAppend(&text, {" to ", Named(to, action.to)});
    }
  } else if (action.tool == "upload") {
    text = base::StrCat({"give ", TruncateAgentText(AgentFilesText(action.files), kAgentMaxFilesText), " to ", name});
  } else {
    text = base::StrCat({action.tool, " ", name});
  }
  if (url.is_valid() && url.has_host()) {
    base::StrAppend(&text, {" on ", TruncateAgentText(url.host(), 253)});
  }
  return text;
}

bool IsAgentActionTool(std::string_view tool) {
  constexpr auto kActions = std::to_array<std::string_view>(
      {"click", "hover", "scroll", "fill", "type", "select", "press", "drag", "upload"});
  return std::ranges::find(kActions, tool) != kActions.end();
}

base::expected<AgentAction, std::string> ParseAgentAction(std::string_view tool, const base::DictValue& args) {
  AgentAction action;
  action.tool = std::string(tool);
  auto text = [&](std::string_view key) {
    const std::string* value = args.FindString(key);
    return value ? *value : std::string();
  };
  auto number = [&](std::string_view key, int otherwise) {
    const std::optional<double> value = args.FindDouble(key);
    return value ? static_cast<int>(std::clamp(*value, -100000.0, 100000.0)) : otherwise;
  };
  action.ref = text("ref");
  if (action.ref.empty() ? tool != "scroll" : !IsAgentRef(action.ref)) {
    return base::unexpected("Give a ref from the last snapshot, like e2");
  }
  if (tool == "fill") {
    action.text = text("text");
    if (!args.FindString("text") || action.text.size() > kAgentMaxFillChars) {
      return base::unexpected("fill needs text, at most 4096 characters");
    }
  } else if (tool == "type") {
    action.text = text("text");
    action.clear = args.FindBool("clear").value_or(false);
    const std::u16string typed = base::UTF8ToUTF16(action.text);
    if (typed.size() > kAgentMaxTypeChars || (typed.empty() && !action.clear)) {
      return base::unexpected("type needs text, at most 2000 characters");
    }
    for (char16_t c : typed) {
      if ((c < 0x20 && c != u'\n') || c == 0x7f) {
        return base::unexpected("type takes text and new lines. For Tab and other keys, use press.");
      }
    }
  } else if (tool == "press") {
    action.text = text("key");
    if (!IsAgentKey(action.text)) {
      return base::unexpected(
          "press takes Enter, Tab, Escape, an arrow or one character, with keys held before it: Shift+Tab, Meta+k");
    }
  } else if (tool == "select") {
    action.text = text("option");
    if (action.text.empty() || action.text.size() > 1000) {
      return base::unexpected("select needs an option, by its words or its value");
    }
  } else if (tool == "scroll") {
    action.text = text("direction");
    action.amount = number("amount", 0);
    if (action.amount < 0) {
      return base::unexpected("scroll's amount is a number of pixels, 0 or more");
    }
    if (action.ref.empty() && action.text.empty()) {
      return base::unexpected("scroll needs a direction or a ref");
    }
  } else if (tool == "drag") {
    action.to = text("to");
    action.dx = number("dx", 0);
    action.dy = number("dy", 0);
    if (action.to.empty() ? !action.dx && !action.dy : !IsAgentRef(action.to)) {
      return base::unexpected("drag needs to, a ref to drop it on, or dx and dy in pixels");
    }
    if (!action.to.empty() && AgentRefPlaceOf(action.ref).frame != AgentRefPlaceOf(action.to).frame) {
      return base::unexpected("Rio can't drag into or out of a frame from another origin. Ask the user with handoff.");
    }
  } else if (tool == "click") {
    action.button = text("button");
    if (action.button == "left") {
      action.button.clear();
    }
    action.count = number("count", 1);
    if (action.count < 1 || action.count > 3) {
      return base::unexpected("click's count is 1, 2 or 3");
    }
    if (const base::ListValue* held = args.FindList("modifiers")) {
      for (const base::Value& key : *held) {
        int bit = 0;
        if (SplitKey(base::StrCat({key.is_string() ? key.GetString() : "", "+a"}), &bit) != "a") {
          return base::unexpected("click's modifiers are shift, control, alt and meta");
        }
        action.modifiers |= bit;
      }
    }
  } else if (tool == "upload") {
    if (const base::ListValue* files = args.FindList("files")) {
      for (const base::Value& file : *files) {
        if (file.is_string()) {
          action.files.push_back(file.GetString());
        }
      }
    }
    if (action.files.empty() || action.files.size() > kAgentMaxUploadFiles) {
      return base::unexpected("upload needs files, 1 to 10 full paths");
    }
    for (const std::string& file : action.files) {
      if (!file.starts_with('/') || file.size() > 1024 || file.find('\0') != std::string::npos) {
        return base::unexpected("upload's files are full paths, like /Users/you/report.pdf");
      }
    }
  }
  return action;
}

base::expected<AgentView, std::string> ParseAgentView(const base::DictValue& args) {
  AgentView view;
  for (const auto& [key, side] : {std::pair("width", &view.width), std::pair("height", &view.height)}) {
    if (const std::optional<double> value = args.FindDouble(key)) {
      if (*value < kAgentMinViewSize || *value > kAgentMaxViewSize) {
        return base::unexpected("width and height are 200 to 4000 pixels");
      }
      *side = static_cast<int>(*value);
    }
  }
  view.phone = args.FindBool("phone").value_or(false);
  view.reset = args.FindBool("reset").value_or(false);
  if (const std::string* scheme = args.FindString("scheme")) {
    view.scheme = *scheme;
  }
  if (!view.width && (view.height || view.phone)) {
    return base::unexpected("Give a width too");
  }
  if (!view.width && view.scheme.empty() && !view.reset) {
    return base::unexpected("emulate needs a width, a scheme or reset");
  }
  return view;
}

std::string AgentViewText(const AgentView& view) {
  std::string text;
  if (view.width) {
    text = base::NumberToString(view.width);
    if (view.height) {
      base::StrAppend(&text, {" by ", base::NumberToString(view.height)});
    } else {
      text += " wide";
    }
    if (view.phone) {
      text += " as on a phone";
    }
  }
  if (!view.scheme.empty()) {
    base::StrAppend(&text, {text.empty() ? "" : ", ", view.scheme});
  }
  return text.empty() ? "As its tab again." : text + ".";
}

std::string AgentUploadProblem(std::string_view path, std::string_view home) {
  constexpr auto kNoCase = base::CompareCase::INSENSITIVE_ASCII;
  // The same folders by their other name: a resolved path keeps the data volume's.
  constexpr std::string_view kDataVolume = "/system/volumes/data";
  for (std::string_view* name : {&path, &home}) {
    while (base::StartsWith(*name, base::StrCat({kDataVolume, "/"}), kNoCase)) {
      name->remove_prefix(kDataVolume.size());
    }
  }
  for (std::string_view part : base::SplitStringPiece(path, "/", base::KEEP_WHITESPACE, base::SPLIT_WANT_NONEMPTY)) {
    if (part.starts_with('.')) {
      return "Rio gives pages no hidden files";
    }
  }
  constexpr char kLibrary[] = "Rio gives pages no files from the Library folder";
  if (home.empty()) {
    return kLibrary;
  }
  const std::string library = base::StrCat({base::TrimString(home, "/", base::TRIM_TRAILING), "/library/"});
  if (base::StartsWith(path, library, kNoCase)) {
    // iCloud Drive and the other cloud drives keep the user's own files there.
    return base::StartsWith(path, library + "mobile documents/", kNoCase) ||
                   base::StartsWith(path, library + "cloudstorage/", kNoCase)
               ? std::string()
               : kLibrary;
  }
  // The Mac's own Library, the system's, and every other user's.
  const std::vector<std::string_view> parts =
      base::SplitStringPiece(path, "/", base::KEEP_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
  auto is = [&](size_t i, std::string_view name) {
    return i < parts.size() && base::EqualsCaseInsensitiveASCII(parts[i], name);
  };
  return is(0, "library") || (is(0, "system") && is(1, "library")) || (is(0, "users") && is(2, "library"))
             ? std::string(kLibrary)
             : std::string();
}

AgentPause ClassifyAgentDownload(const GURL& url, const AgentPageFacts& page) {
  const AgentPause by_page = ClassifyAgentPage(url, page);
  return by_page == AgentPause::kNone ? AgentPause::kDownload : by_page;
}

std::string AgentFilesText(const std::vector<std::string>& files) {
  std::vector<std::string> names;
  for (const std::string& file : files) {
    const std::vector<std::string_view> parts =
        base::SplitStringPiece(file, "/", base::KEEP_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
    if (parts.empty()) {
      continue;
    }
    names.push_back(parts.size() > 1 ? base::StrCat({parts.back(), " (", parts[parts.size() - 2], ")"})
                                     : std::string(parts.back()));
  }
  return base::JoinString(names, ", ");
}

AgentPause ClassifyAgentStep(const GURL& url,
                             const AgentPageFacts& page,
                             const AgentAction& action,
                             const AgentTargetFacts* target,
                             const AgentTargetFacts* to) {
  AgentPause pause = AgentPause::kNone;
  if (target) {
    const AgentTargetFacts met = AgentEffectiveTarget(*target, action.tool, action.text);
    pause = ClassifyAgentAction(url, page, &met);
  } else {
    pause = ClassifyAgentAction(url, page, nullptr);
  }
  if (pause == AgentPause::kNone && to) {
    pause = ClassifyAgentAction(url, page, to);
  }
  return pause == AgentPause::kNone && action.tool == "upload" ? AgentPause::kUpload : pause;
}

AgentPause ClassifyAgentDialog(const GURL& url, const AgentPageFacts& page, const std::string* message, bool accept) {
  if (!accept) {
    return AgentPause::kNone;
  }
  const AgentPause by_page = ClassifyAgentPage(url, page);
  if (by_page != AgentPause::kNone) {
    return by_page;
  }
  return !message || IsPurchaseLabel(*message) ? AgentPause::kPurchase : AgentPause::kNone;
}

std::string AgentCodeIdentity(std::string_view team_id,
                              std::string_view signing_id,
                              std::string_view cdhash,
                              bool apple) {
  if (!team_id.empty() && !signing_id.empty()) {
    return base::StrCat({"team:", team_id, "/", signing_id});
  }
  if (apple && !signing_id.empty()) {
    return base::StrCat({"apple:", signing_id});
  }
  return cdhash.empty() ? std::string() : base::StrCat({"cdhash:", base::ToLowerASCII(cdhash)});
}

std::string AgentCallerIdentity(std::string_view app_path,
                                std::string_view code,
                                std::string_view process,
                                int connection) {
  if (code.empty()) {
    return base::StrCat({"connection:", base::NumberToString(connection)});
  }
  std::string identity = base::StrCat({"app:", app_path, "\ncode:", code});
  if (!process.empty()) {
    base::StrAppend(&identity, {"\nprocess:", process});
  }
  return identity;
}

bool ShellRunsOneCommand(const std::vector<std::string>& args) {
  for (size_t i = 1; i < args.size(); ++i) {
    const std::string& arg = args[i];
    if (arg == "--" || arg.size() < 2 || (arg[0] != '-' && arg[0] != '+')) {
      return false;
    }
    if (arg[0] == '-' && arg[1] != '-' && arg.find('c') != std::string::npos) {
      return true;
    }
  }
  return false;
}

bool IsKnownShell(std::string_view exe, std::string_view code, bool apple, base::span<const std::string> listed) {
  static constexpr auto kAppleShells = std::to_array<std::string_view>(
      {"/bin/zsh", "/bin/bash", "/bin/sh", "/bin/dash", "/bin/ksh", "/bin/csh", "/bin/tcsh"});
  if (apple && std::ranges::find(kAppleShells, exe) != kAppleShells.end()) {
    return true;
  }
  static constexpr auto kShells =
      std::to_array<std::string_view>({"zsh", "bash", "sh", "dash", "ksh", "fish", "csh", "tcsh"});
  const size_t slash = exe.rfind('/');
  if (code.empty() || !exe.starts_with('/') || slash == std::string_view::npos ||
      std::ranges::find(kShells, exe.substr(slash + 1)) == kShells.end()) {
    return false;
  }
  if (std::ranges::find(listed, exe) != listed.end()) {
    return true;
  }
  // Homebrew's kegs: <prefix>/Cellar/<formula>/<version>/bin/<name>.
  static constexpr auto kKegs = std::to_array<std::pair<std::string_view, std::string_view>>(
      {{"zsh", "zsh"}, {"bash", "bash"}, {"dash", "dash"}, {"ksh93", "ksh"}, {"fish", "fish"}, {"tcsh", "tcsh"}});
  for (std::string_view prefix : {"/opt/homebrew/Cellar/", "/usr/local/Cellar/"}) {
    for (const auto& [formula, name] : kKegs) {
      const std::string keg = base::StrCat({prefix, formula, "/"});
      const std::string bin = base::StrCat({"/bin/", name});
      if (!exe.starts_with(keg) || !exe.ends_with(bin) || exe.size() <= keg.size() + bin.size()) {
        continue;
      }
      const std::string_view version = exe.substr(keg.size(), exe.size() - keg.size() - bin.size());
      return version != "." && version != ".." && version.find('/') == std::string_view::npos;
    }
  }
  return false;
}

std::string AgentIdentityProcess(std::string_view identity) {
  constexpr std::string_view kProcess = "\nprocess:";
  const size_t at = identity.find(kProcess);
  return at == std::string_view::npos ? std::string() : std::string(identity.substr(at + kProcess.size()));
}

bool IsAgentTeamId(std::string_view team) {
  return team.size() == 10 &&
         std::ranges::all_of(team, [](char c) { return base::IsAsciiUpper(c) || base::IsAsciiDigit(c); });
}

bool IsAgentBundleId(std::string_view id) {
  return !id.empty() && id.size() <= 255 && std::ranges::all_of(id, [](char c) {
    return base::IsAsciiAlpha(c) || base::IsAsciiDigit(c) || c == '.' || c == '-';
  });
}

std::optional<AgentVerifiedApp> VerifyAgentApp(AgentAppSigner signer,
                                               std::string_view team_id,
                                               std::string_view signing_id,
                                               std::string_view bundle_id,
                                               std::string_view name) {
  if (signer == AgentAppSigner::kNone || signing_id != bundle_id || !IsAgentBundleId(bundle_id)) {
    return std::nullopt;
  }
  if (signer != AgentAppSigner::kApple && !IsAgentTeamId(team_id)) {
    return std::nullopt;
  }
  return AgentVerifiedApp{signer == AgentAppSigner::kApple ? std::string(kAgentAppleTeam) : std::string(team_id),
                          std::string(bundle_id), CleanAgentClientName(name.empty() ? bundle_id : name)};
}

std::optional<AgentVerifiedApp> AgentAlwaysAppFrom(const base::DictValue& row) {
  const std::string* team = row.FindString("teamId");
  const std::string* bundle = row.FindString("bundleId");
  const std::string* name = row.FindString("name");
  if (!team || !bundle || !name || !IsAgentBundleId(*bundle) ||
      (*team != kAgentAppleTeam && !IsAgentTeamId(*team))) {
    return std::nullopt;
  }
  return AgentVerifiedApp{*team, *bundle, CleanAgentClientName(name->empty() ? *bundle : *name)};
}

bool AgentAppMadeRequest(const AgentVerifiedApp& app,
                         std::string_view app_path,
                         std::string_view exe,
                         std::string_view code) {
  if (code.empty() || exe.empty()) {
    return false;
  }
  if (app.team_id != kAgentAppleTeam && code.starts_with(base::StrCat({"team:", app.team_id, "/"}))) {
    return true;
  }
  while (app_path.size() > 1 && app_path.back() == '/') {
    app_path.remove_suffix(1);
  }
  return app_path.ends_with(".app") && (exe == app_path || exe.starts_with(base::StrCat({app_path, "/"})));
}

std::string AgentCallerProgram(std::string_view app_path,
                               std::string_view exe_path,
                               std::string_view code,
                               std::string_view process,
                               bool shell) {
  if (code.empty() || exe_path.empty()) {
    return std::string();
  }
  std::string program = base::StrCat({"app:", app_path, "\nexe:", exe_path, "\ncode:", code});
  // A shell, or Apple's code outside its own app (python3, perl, osascript, make, time), runs whatever script or
  // command it is given, so its Allow stays with that process.
  const bool in_app =
      !app_path.empty() && (exe_path == app_path || exe_path.starts_with(base::StrCat({app_path, "/"})));
  if (shell || (code.starts_with("apple:") && !in_app)) {
    if (process.empty()) {
      return std::string();
    }
    base::StrAppend(&program, {"\nprocess:", process});
  }
  return program;
}

std::string AgentCallerFrom(std::string_view app_path,
                            std::string_view exe_path,
                            std::string_view code,
                            std::string_view home) {
  std::string_view app_name = app_path;
  while (app_name.size() > 1 && app_name.back() == '/') {
    app_name.remove_suffix(1);
  }
  if (const size_t slash = app_name.rfind('/'); slash != std::string_view::npos) {
    app_name.remove_prefix(slash + 1);
  }
  if (app_name.ends_with(".app")) {
    app_name.remove_suffix(4);
  }
  const bool in_app = !app_path.empty() && (exe_path.empty() || exe_path == app_path ||
                                            exe_path.starts_with(base::StrCat({app_path, "/"})));
  const bool team = code.starts_with("team:");
  const bool apple = code.starts_with("apple:");
  std::string_view folder = app_path;
  while (folder.size() > 1 && folder.back() == '/') {
    folder.remove_suffix(1);
  }
  folder = folder.substr(0, folder.rfind('/') + 1);
  while (home.size() > 1 && home.back() == '/') {
    home.remove_suffix(1);
  }
  // Apple's own apps live on the sealed system volume; a team's are installed in an Applications folder.
  const bool named = (apple && folder.starts_with("/System/")) ||
                     (team && (folder == "/Applications/" || folder == "/Applications/Utilities/" ||
                               (!home.empty() && folder == base::StrCat({home, "/Applications/"}))));
  std::string from;
  if (in_app) {
    from = named ? std::string(app_name) : std::string(app_path);
  } else if (!exe_path.empty()) {
    from = app_path.empty() ? std::string(exe_path) : base::StrCat({exe_path, " in ", app_name});
  } else {
    return "an unknown program";
  }
  if (!team && !apple) {
    from = base::StrCat({TruncateAgentText(from, 280), ", not verified"});
  }
  return TruncateAgentText(from, 300);
}

std::optional<AgentKeyStroke> AgentKeyStrokeFor(std::string_view key) {
  if (!IsAgentKey(key)) {
    return std::nullopt;
  }
  int held = 0;
  key = SplitKey(key, &held);
  const bool types = !(held & (kAgentControl | kAgentAlt | kAgentMeta));
  struct NamedKey {
    std::string_view name;
    std::string_view key;
    std::string_view code;
    int windows_key_code;
    char16_t text;
  };
  // Windows key codes from ui/events/keycodes/keyboard_codes_posix.h.
  constexpr auto kNamed = std::to_array<NamedKey>({{"Enter", "Enter", "Enter", 0x0D, u'\r'},
                                                {"Tab", "Tab", "Tab", 0x09, 0},
                                                {"Escape", "Escape", "Escape", 0x1B, 0},
                                                {"Backspace", "Backspace", "Backspace", 0x08, 0},
                                                {"Delete", "Delete", "Delete", 0x2E, 0},
                                                {"ArrowLeft", "ArrowLeft", "ArrowLeft", 0x25, 0},
                                                {"ArrowUp", "ArrowUp", "ArrowUp", 0x26, 0},
                                                {"ArrowRight", "ArrowRight", "ArrowRight", 0x27, 0},
                                                {"ArrowDown", "ArrowDown", "ArrowDown", 0x28, 0},
                                                {"Home", "Home", "Home", 0x24, 0},
                                                {"End", "End", "End", 0x23, 0},
                                                {"PageUp", "PageUp", "PageUp", 0x21, 0},
                                                {"PageDown", "PageDown", "PageDown", 0x22, 0},
                                                {"Space", " ", "Space", 0x20, u' '}});
  for (const NamedKey& named : kNamed) {
    if (key == named.name) {
      return AgentKeyStroke{std::string(named.key), std::string(named.code), named.windows_key_code,
                            types ? named.text : char16_t{0}, held};
    }
  }
  const char c = (held & kAgentShift) ? base::ToUpperASCII(key[0]) : key[0];
  AgentKeyStroke stroke{std::string(1, c), "", 0, types ? static_cast<char16_t>(c) : char16_t{0}, held};
  if (base::IsAsciiAlpha(c)) {
    const char upper = base::ToUpperASCII(c);
    stroke.code = base::StrCat({"Key", std::string(1, upper)});
    stroke.windows_key_code = upper;
  } else if (base::IsAsciiDigit(c)) {
    stroke.code = base::StrCat({"Digit", std::string(1, c)});
    stroke.windows_key_code = c;
  } else if (c == ' ') {
    stroke.code = "Space";
    stroke.windows_key_code = 0x20;
  }
  return stroke;
}

std::string TruncateAgentText(std::string_view text, size_t max_bytes) {
  return std::string(base::TruncateUTF8ToByteSize(text, max_bytes));
}

AgentPause ClassifyAgentPage(const GURL& url, const AgentPageFacts& facts) {
  for (const std::string& host : facts.frame_hosts) {
    if (IsPaymentFrameHost(host)) {
      return AgentPause::kPurchase;
    }
  }
  if (url.is_valid() && url.SchemeIsHTTPOrHTTPS()) {
    const std::string host = base::ToLowerASCII(url.host());
    const std::string domain = net::registry_controlled_domains::GetDomainAndRegistry(
        url, net::registry_controlled_domains::INCLUDE_PRIVATE_REGISTRIES);
    for (std::string_view bank : kBankDomains) {
      if (domain == bank) {
        return AgentPause::kBank;
      }
    }
    if (ContainsAny(host, kBankHostWords)) {
      return AgentPause::kBank;
    }
    const std::string path = base::ToLowerASCII(url.path());
    if (facts.payment_field || ContainsAny(path, kPurchaseWords)) {
      return AgentPause::kPurchase;
    }
    if (facts.password_field || ContainsAny(path, kSignInWords) || host.starts_with("login.") ||
        host.starts_with("accounts.") || host.starts_with("auth.")) {
      return AgentPause::kSignIn;
    }
    return AgentPause::kNone;
  }
  if (facts.payment_field) {
    return AgentPause::kPurchase;
  }
  return facts.password_field ? AgentPause::kSignIn : AgentPause::kNone;
}

base::expected<AgentReadArgs, std::string> ParseAgentReadArgs(const base::DictValue& args) {
  AgentReadArgs read;
  if (const base::Value* offset = args.Find("offset")) {
    const std::optional<size_t> number = WholeNumber(*offset);
    if (!number) {
      return base::unexpected("read's offset is a whole number, 0 or more");
    }
    read.offset = *number;
  }
  if (const base::Value* limit = args.Find("limit")) {
    const std::optional<size_t> number = WholeNumber(*limit);
    if (!number || *number == 0) {
      return base::unexpected("read's limit is a whole number, 1 or more");
    }
    read.limit = std::min(*number, kAgentReadMaxLimit);
  }
  if (const base::Value* find = args.Find("find")) {
    if (!find->is_string() || find->GetString().size() > kAgentReadMaxFind) {
      return base::unexpected("read's find is text, at most 200 characters");
    }
    read.find = find->GetString();
  }
  return read;
}

std::string AgentReadAnswer(std::string_view header, std::string_view text, bool cut, const AgentReadArgs& args) {
  std::u16string all = base::UTF8ToUTF16(text);
  std::string out = base::StrCat({header, "\n"});
  if (!args.find.empty()) {
    size_t blocks = 0;
    all = MatchingBlocks(all, base::UTF8ToUTF16(args.find), &blocks);
    if (all.empty()) {
      base::StrAppend(&out,
                      {"[None of the page's ", base::NumberToString(blocks), " blocks hold \"", args.find, "\".]"});
      return out;
    }
  } else if (all.empty()) {
    return out + "[No text on this page.]";
  }
  const size_t total = all.size();
  if (args.offset >= total) {
    base::StrAppend(&out, {"[Nothing at offset ", base::NumberToString(args.offset), ". The text has ",
                           base::NumberToString(total), " characters.]"});
    return out;
  }
  const auto is_lead = [](char16_t c) { return (c & 0xFC00) == 0xD800; };
  const auto is_trail = [](char16_t c) { return (c & 0xFC00) == 0xDC00; };
  size_t start = args.offset;
  if (start > 0 && is_trail(all[start]) && is_lead(all[start - 1])) {
    ++start;
  }
  size_t end = std::min(total, start + args.limit);
  if (end < total) {
    // Ends with a whole block when one fits, else inside the block but never inside a character.
    const size_t newline = all.rfind(u'\n', end - 1);
    if (newline != std::u16string::npos && newline >= start) {
      end = newline + 1;
    } else if (is_lead(all[end - 1])) {
      end = end - 1 > start ? end - 1 : end + 1;
    }
  }
  std::u16string_view page = std::u16string_view(all).substr(start, end - start);
  while (!page.empty() && page.back() == u'\n') {
    page.remove_suffix(1);
  }
  base::StrAppend(&out, {base::UTF16ToUTF8(page), "\n"});
  if (end < total) {
    base::StrAppend(&out, {"[Characters ", base::NumberToString(start), " to ", base::NumberToString(end), " of ",
                           base::NumberToString(total), ". Read on with offset ", base::NumberToString(end), ".]"});
  } else if (start > 0) {
    base::StrAppend(&out, {"[Characters ", base::NumberToString(start), " to ", base::NumberToString(end), " of ",
                           base::NumberToString(total), ". This is the end.]"});
  }
  if (end == total && cut) {
    base::StrAppend(&out, {start > 0 ? "\n" : "", "[Rio stopped reading here: the page is longer than it reads.]"});
  }
  while (!out.empty() && out.back() == '\n') {
    out.pop_back();
  }
  return out;
}

std::optional<AgentCall> ParseAgentCall(std::string_view line) {
  if (line.empty() || line.size() > kAgentMaxLineBytes) {
    return std::nullopt;
  }
  std::optional<base::Value> value = base::JSONReader::Read(line, base::JSON_PARSE_RFC);
  if (!value || !value->is_dict()) {
    return std::nullopt;
  }
  base::DictValue& dict = value->GetDict();
  const std::string* method = dict.FindString("method");
  if (!method || method->empty() || method->size() > 64) {
    return std::nullopt;
  }
  AgentCall call;
  if (base::Value* id = dict.Find("id"); id && (id->is_int() || id->is_string())) {
    call.id = id->Clone();
  }
  base::DictValue* params = dict.FindDict("params");
  if (*method == "tools/call") {
    const std::string* name = params ? params->FindString("name") : nullptr;
    if (!name) {
      return std::nullopt;
    }
    call.method = *name;
    if (base::DictValue* args = params->FindDict("arguments")) {
      call.args = std::move(*args);
    }
    return call;
  }
  call.method = *method;
  if (params) {
    call.args = std::move(*params);
  }
  return call;
}

std::string CleanAgentClientName(std::string_view raw) {
  std::u16string text = base::UTF8ToUTF16(raw);
  std::u16string out;
  for (char16_t c : text) {
    if (c >= 0x20 && c != 0x7f && !(c >= 0x2028 && c <= 0x202e) && !(c >= 0x2066 && c <= 0x2069)) {
      out.push_back(c);
    }
  }
  std::u16string trimmed;
  base::TrimWhitespace(out, base::TRIM_ALL, &trimmed);
  if (trimmed.size() > kAgentMaxClientChars) {
    trimmed.resize(kAgentMaxClientChars);
  }
  return trimmed.empty() ? std::string("An agent") : base::UTF16ToUTF8(trimmed);
}

std::vector<std::string_view> AgentAppBundleIds(std::string_view client) {
  constexpr std::string_view kClaude = "com.anthropic.claudefordesktop";
  constexpr std::string_view kCodex = "com.openai.codex";
  constexpr std::string_view kChatGpt = "com.openai.chat";
  constexpr std::string_view kCursor = "com.todesktop.230313mzl4w4u92";
  // The first word, lowercased: "claude-code" and "Claude Code" both start with "claude".
  std::string word;
  for (char c : client) {
    if (!base::IsAsciiAlphaNumeric(c)) {
      break;
    }
    word.push_back(base::ToLowerASCII(c));
  }
  if (word == "claude") {
    return {kClaude};
  }
  if (word == "codex") {
    return {kCodex, kChatGpt};
  }
  if (word == "chatgpt" || word == "openai") {
    return {kChatGpt, kCodex};
  }
  if (word == "cursor") {
    return {kCursor};
  }
  return {};
}

bool IsAgentAppFor(std::string_view client, std::string_view bundle_id, std::string_view code) {
  const std::vector<std::string_view> ids = AgentAppBundleIds(client);
  if (bundle_id.empty() || std::ranges::find(ids, bundle_id) == ids.end()) {
    return false;
  }
  // The Developer ID teams of those apps' makers, as codesign reports them: Anthropic's for Claude, OpenAI's for
  // Codex and ChatGPT, Anysphere's for Cursor.
  struct Team {
    std::string_view bundle_id;
    std::string_view team;
  };
  constexpr auto kTeams = std::to_array<Team>({{"com.anthropic.claudefordesktop", "Q6L2SF6YDW"},
                                               {"com.openai.codex", "2DC432GLL2"},
                                               {"com.openai.chat", "2DC432GLL2"},
                                               {"com.todesktop.230313mzl4w4u92", "VDXQ22DGB9"}});
  for (const Team& team : kTeams) {
    if (team.bundle_id == bundle_id) {
      return code.starts_with(base::StrCat({"team:", team.team, "/"}));
    }
  }
  return false;
}

bool IsAgentIconPng(base::span<const uint8_t> png) {
  constexpr auto kSignature = std::to_array<uint8_t>({0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a});
  return png.size() > kSignature.size() && png.size() <= kAgentIconMaxBytes &&
         std::ranges::equal(png.first(kSignature.size()), kSignature);
}

std::string AgentIconDataUrl(base::span<const uint8_t> png) {
  return IsAgentIconPng(png) ? base::StrCat({"data:image/png;base64,", base::Base64Encode(png)}) : std::string();
}

bool IsTopLevelAppBundle(std::string_view path) {
  while (path.size() > 1 && path.back() == '/') {
    path.remove_suffix(1);
  }
  return path.size() > 4 && path.ends_with(".app") && path.find(".app/") == std::string_view::npos &&
         path.find(".framework/") == std::string_view::npos;
}

AgentOwnerStep AgentOwnerStepOf(std::string_view path,
                                bool above_speaker,
                                base::FunctionRef<std::optional<std::vector<std::string>>()> env) {
  if (!IsTopLevelAppBundle(path) || !above_speaker) {
    return AgentOwnerStep::kWalkOn;
  }
  const std::optional<std::vector<std::string>> vars = env();
  if (!vars) {
    return AgentOwnerStep::kNoOwner;
  }
  // Electron runs as Node when the variable is set to anything but empty.
  constexpr std::string_view kRunAsNode = "ELECTRON_RUN_AS_NODE=";
  for (const std::string& var : *vars) {
    if (var.starts_with(kRunAsNode) && var.size() > kRunAsNode.size()) {
      return AgentOwnerStep::kNoOwner;
    }
  }
  return AgentOwnerStep::kOwner;
}

std::optional<int> AgentAppProcess(int pid,
                                   int self,
                                   base::FunctionRef<int(int)> parent,
                                   base::FunctionRef<bool(int)> has_app) {
  std::set<int> seen;
  for (int step = 0; step < kMaxAgentProcessDepth; ++step) {
    if (pid <= 1 || pid == self || !seen.insert(pid).second) {
      return std::nullopt;
    }
    if (has_app(pid)) {
      return pid;
    }
    pid = parent(pid);
  }
  return std::nullopt;
}

AgentRefPlace AgentRefPlaceOf(std::string_view ref) {
  AgentRefPlace place;
  const size_t at = ref.find('e');
  if (ref.starts_with('f') && at != std::string_view::npos && base::StringToInt(ref.substr(1, at - 1), &place.frame)) {
    ref.remove_prefix(at);
  }
  place.ref = std::string(ref);
  return place;
}

std::string AgentRefIn(int frame, std::string_view ref) {
  return frame ? base::StrCat({"f", base::NumberToString(frame), ref}) : std::string(ref);
}

bool IsAgentRef(std::string_view ref) {
  if (ref.starts_with('f')) {
    const size_t at = ref.find('e');
    if (at == std::string_view::npos || at < 2 || at > 4 || ref[1] == '0' ||
        !std::ranges::all_of(ref.substr(1, at - 1), [](char c) { return base::IsAsciiDigit(c); })) {
      return false;
    }
    ref.remove_prefix(at);
  }
  if (ref.size() < 2 || ref.size() > 7 || ref[0] != 'e') {
    return false;
  }
  for (char c : ref.substr(1)) {
    if (!base::IsAsciiDigit(c)) {
      return false;
    }
  }
  return true;
}

bool IsAgentKey(std::string_view key) {
  constexpr auto kNamed = std::to_array<std::string_view>({"Enter", "Tab", "Escape", "Backspace", "Delete", "ArrowUp",
                                                           "ArrowDown", "ArrowLeft", "ArrowRight", "Space", "Home", "End",
                                                           "PageUp", "PageDown"});
  int held = 0;
  key = SplitKey(key, &held);
  for (std::string_view named : kNamed) {
    if (key == named) {
      return true;
    }
  }
  return key.size() == 1 && base::IsAsciiPrintable(key[0]);
}

bool IsAgentSelector(std::string_view selector) {
  constexpr auto kAttributes = std::to_array<std::string_view>({"role", "type", "name", "data-testid", "data-test",
                                                                "aria-label", "aria-busy", "aria-expanded", "disabled"});
  if (selector.empty() || selector.size() > 300) {
    return false;
  }
  auto word = [](char c) { return base::IsAsciiAlphaNumeric(c) || c == '-' || c == '_'; };
  for (size_t i = 0; i < selector.size(); ++i) {
    const char c = selector[i];
    if (c != '[') {
      if (!word(c) && std::string_view(" .#>+~,*").find(c) == std::string_view::npos) {
        return false;
      }
      continue;
    }
    // [name] or [name op "words"].
    const size_t start = ++i;
    while (i < selector.size() && word(selector[i])) {
      ++i;
    }
    if (std::ranges::find(kAttributes, selector.substr(start, i - start)) == kAttributes.end()) {
      return false;
    }
    if (i < selector.size() && std::string_view("~|^$*").find(selector[i]) != std::string_view::npos) {
      ++i;
      if (i >= selector.size() || selector[i] != '=') {
        return false;
      }
    }
    if (i < selector.size() && selector[i] == '=') {
      ++i;
      const char quote = i < selector.size() ? selector[i] : '\0';
      if (quote != '"' && quote != '\'') {
        return false;
      }
      const size_t end = selector.find(quote, i + 1);
      if (end == std::string_view::npos ||
          selector.substr(i + 1, end - i - 1).find_first_of("\\\n") != std::string_view::npos) {
        return false;
      }
      i = end + 1;
    }
    if (i >= selector.size() || selector[i] != ']') {
      return false;
    }
  }
  return true;
}

std::string AgentResultLine(const base::Value& id, base::Value result) {
  std::string line;
  base::JSONWriter::Write(
      base::DictValue().Set("jsonrpc", "2.0").Set("id", id.Clone()).Set("result", std::move(result)), &line);
  return line + "\n";
}

std::string AgentErrorLine(const base::Value& id, int code, std::string_view message) {
  std::string line;
  base::JSONWriter::Write(base::DictValue()
                              .Set("jsonrpc", "2.0")
                              .Set("id", id.Clone())
                              .Set("error", base::DictValue().Set("code", code).Set("message", message)),
                          &line);
  return line + "\n";
}

}  // namespace clu
