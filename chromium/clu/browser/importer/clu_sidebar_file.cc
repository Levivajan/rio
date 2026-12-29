// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/importer/clu_sidebar_file.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <map>
#include <set>
#include <utility>

#include "base/containers/fixed_flat_map.h"
#include "base/functional/function_ref.h"
#include "base/i18n/char_iterator.h"
#include "base/json/json_reader.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversion_utils.h"
#include "base/strings/utf_string_conversions.h"
#include "base/values.h"
#include "clu/browser/importer/clu_import_rules.h"
#include "clu/browser/model/clu_tab_rules.h"
#include "clu/browser/spaces/clu_space_rules.h"
#include "third_party/icu/source/common/unicode/uchar.h"

namespace clu {

namespace {

constexpr size_t kMaxEmojiUnits = 8;
constexpr size_t kMaxThemeWalk = 2000;

using Pair = std::pair<const base::Value*, const base::Value*>;

// A flat alternating array read in pairs; an odd tail is ignored, anything but a list reads as none.
std::vector<Pair> Pairs(const base::Value* raw) {
  std::vector<Pair> out;
  if (!raw || !raw->is_list()) {
    return out;
  }
  const base::ListValue& list = raw->GetList();
  for (size_t i = 0; i + 1 < list.size(); i += 2) {
    out.emplace_back(&list[i], &list[i + 1]);
  }
  return out;
}

const base::DictValue* Dict(const base::Value* value) {
  return value ? value->GetIfDict() : nullptr;
}

bool IsBaseName(std::string_view s) {
  if (s.empty() || s.size() > 64) {
    return false;
  }
  return std::all_of(s.begin(), s.end(), [](char c) {
    return base::IsAsciiAlphaNumeric(c) || c == '_' || c == ' ' || c == '.' ||
           c == '-';
  });
}

// `{default: {}}` is "default"; `{custom: {_0: {directoryBasename}}}` is "custom:<name>"; junk is "default".
std::string ProfileKey(const base::Value* raw) {
  const base::DictValue* custom = Dict(raw) ? Dict(raw)->FindDict("custom") : nullptr;
  const base::DictValue* inner = custom ? custom->FindDict("_0") : nullptr;
  const std::string* base = inner ? inner->FindString("directoryBasename") : nullptr;
  return base && IsBaseName(*base) ? base::StrCat({"custom:", *base})
                                   : std::string("default");
}

// The `machineID` of a `custom` profile, empty for `default` and junk. The file keeps the favorites containers of
// every machine the account synced from; only this machine's belong to the import.
std::string MachineOf(const base::Value* raw) {
  const base::DictValue* custom = Dict(raw) ? Dict(raw)->FindDict("custom") : nullptr;
  const base::DictValue* inner = custom ? custom->FindDict("_0") : nullptr;
  const std::string* machine = inner ? inner->FindString("machineID") : nullptr;
  return machine ? *machine : std::string();
}

// /\p{Extended_Pictographic}|\p{Regional_Indicator}|⃣/ and no ASCII letter.
bool LooksLikeEmoji(std::string_view value) {
  if (std::any_of(value.begin(), value.end(),
                  [](char c) { return base::IsAsciiAlpha(c); })) {
    return false;
  }
  for (base::i18n::UTF8CharIterator it(value); !it.end(); it.Advance()) {
    const int32_t c = it.get();
    if (u_hasBinaryProperty(c, UCHAR_EXTENDED_PICTOGRAPHIC) ||
        u_hasBinaryProperty(c, UCHAR_REGIONAL_INDICATOR) || c == 0x20E3) {
      return true;
    }
  }
  return false;
}

std::optional<std::string> EmojiOf(const base::DictValue& custom_info) {
  const base::DictValue* icon = custom_info.FindDict("iconType");
  if (!icon) {
    return std::nullopt;
  }
  for (const char* key : {"emoji_v2", "emoji", "icon"}) {
    // The older form of an emoji is its code point as a number.
    if (const std::optional<int> code = icon->FindInt(key); code && base::IsValidCodepoint(*code)) {
      std::string emoji;
      base::WriteUnicodeCharacter(*code, &emoji);
      if (LooksLikeEmoji(emoji)) {
        return emoji;
      }
      continue;
    }
    const std::string* v = icon->FindString(key);
    if (!v || v->empty() || !base::IsStringUTF8(*v)) {
      continue;
    }
    const size_t units = base::UTF8ToUTF16(*v).size();
    if (units <= kMaxEmojiUnits && LooksLikeEmoji(*v)) {
      return *v;
    }
  }
  return std::nullopt;
}

// A symbol icon ("iconType": {"icon": "planet"}) as the closest glyph Rio bundles.
std::optional<std::string> SymbolOf(const base::DictValue& custom_info) {
  const base::DictValue* icon = custom_info.FindDict("iconType");
  const std::string* v = icon ? icon->FindString("icon") : nullptr;
  if (!v || LooksLikeEmoji(*v)) {
    return std::nullopt;
  }
  return ClosestSpaceSymbol(*v);
}

double Round3(double n) {
  return std::floor(n * 1000 + 0.5) / 1000;
}

std::optional<double> Unit(const base::Value& v) {
  if (!v.is_int() && !v.is_double()) {
    return std::nullopt;
  }
  const double d = v.GetDouble();
  return std::isfinite(d) ? std::optional<double>(std::clamp(d, 0.0, 1.0))
                          : std::nullopt;
}

// `{red, green, blue}` (0..1, or 0..255 when any channel is above 1) to hue 0..360 and HSL saturation 0..1.
std::optional<ThemeColor> ColorOf(const base::DictValue& o) {
  std::array<double, 3> ch = {};
  constexpr std::array<const char*, 3> keys = {"red", "green", "blue"};
  for (size_t i = 0; i < keys.size(); ++i) {
    const base::Value* v = o.Find(keys[i]);
    if (!v || !(v->is_int() || v->is_double()) || !std::isfinite(v->GetDouble())) {
      return std::nullopt;
    }
    ch[i] = v->GetDouble();
  }
  if (const base::Value* alpha = o.Find("alpha");
      alpha && (alpha->is_int() || alpha->is_double()) && alpha->GetDouble() == 0) {
    return std::nullopt;
  }
  const double scale = (ch[0] > 1 || ch[1] > 1 || ch[2] > 1) ? 1 : 255;
  return ThemeColorFromRgb(ch[0] * scale, ch[1] * scale, ch[2] * scale);
}

// Depth first over dictionaries and lists, at most kMaxThemeWalk values; `visit` answering true skips below.
// Dictionary keys are visited in base::DictValue's (sorted) order.
void WalkValues(const base::Value& root,
                base::FunctionRef<bool(std::string_view, const base::Value&)> visit) {
  std::vector<std::pair<std::string, raw_ptr<const base::Value>>> stack;
  stack.emplace_back(std::string(), &root);
  size_t seen = 0;
  while (!stack.empty() && seen++ < kMaxThemeWalk) {
    auto [key, value] = std::move(stack.back());
    stack.pop_back();
    if (visit(key, *value)) {
      continue;
    }
    if (value->is_list()) {
      const base::ListValue& list = value->GetList();
      for (size_t i = list.size(); i-- > 0;) {
        stack.emplace_back(key, &list[i]);
      }
    } else if (value->is_dict()) {
      std::vector<std::pair<std::string, raw_ptr<const base::Value>>> children;
      for (const auto [k, v] : value->GetDict()) {
        children.emplace_back(k, &v);
      }
      for (auto it = children.rbegin(); it != children.rend(); ++it) {
        stack.push_back(std::move(*it));
      }
    }
  }
}

std::optional<SpaceTheme> ThemeOf(const base::Value* raw) {
  if (!Dict(raw)) {
    return std::nullopt;
  }
  SpaceTheme theme;
  auto take = [&](std::string_view, const base::Value& v) {
    if (theme.colors.size() >= kMaxThemeColors || !v.is_dict()) {
      return theme.colors.size() >= kMaxThemeColors;
    }
    std::optional<ThemeColor> c = ColorOf(v.GetDict());
    if (c) {
      theme.colors.push_back(*c);
    }
    return c.has_value();
  };
  if (const base::Value* background = Dict(raw)->Find("background");
      background && background->is_dict()) {
    WalkValues(*background, take);
  }
  if (theme.colors.empty()) {
    WalkValues(*raw, take);
  }
  if (theme.colors.empty()) {
    return std::nullopt;
  }
  std::optional<double> intensity;
  std::optional<double> grain;
  WalkValues(*raw, [&](std::string_view k, const base::Value& v) {
    if (!intensity && (k == "intensity" || k == "intensityFactor")) {
      intensity = Unit(v);
    }
    if (!grain && (k == "noise" || k == "noiseFactor" || k == "grain" ||
                   k == "grainFactor")) {
      grain = Unit(v);
    }
    return false;
  });
  theme.intensity = Round3(intensity.value_or(kDefaultThemeIntensity));
  theme.grain = Round3(grain.value_or(0));
  return theme;
}

enum class Mode { kPinned, kFavorites, kToday };

class Parser {
 public:
  Parser(const base::DictValue& main, SidebarPlan& plan) : plan_(plan) {
    for (const auto& [id, item] : Pairs(main.Find("items"))) {
      if (id->is_string() && item->is_dict()) {
        // An id a damaged file lists twice is its later entry, the one the browser that wrote it shows.
        items_.insert_or_assign(id->GetString(), &item->GetDict());
      }
    }
  }

  // The nodes under a container, preorder. kPinned keeps folders; kFavorites and kToday flatten them. A split view's
  // tabs go into `splits` when it is given.
  std::vector<ImportNode> Collect(const base::Value* container_id,
                                  Mode mode,
                                  std::vector<SidebarSplitPlan>* splits = nullptr) {
    std::vector<ImportNode> out;
    const base::DictValue* container = Enter(container_id);
    if (!container) {
      return out;
    }
    struct Step {
      raw_ptr<const base::Value> id;
      std::string parent_key;
      // The split view this item is a pane of, else empty.
      std::string split_key;
    };
    std::vector<Step> stack;
    auto push = [&](const base::DictValue& item, const std::string& parent,
                    const std::string& split_key) {
      const base::ListValue* ids = item.FindList("childrenIds");
      if (!ids) {
        return;
      }
      for (size_t i = ids->size(); i-- > 0;) {
        stack.push_back({&(*ids)[i], parent, split_key});
      }
    };
    std::vector<SidebarSplitPlan> found;
    std::map<std::string, size_t, std::less<>> split_index;
    // What each split of `found` says about its panes, until the panes that come over are known.
    struct SplitDetails {
      std::map<std::string, double> factors;
      std::string focused_key;
    };
    std::vector<SplitDetails> details;
    push(*container, std::string(), std::string());
    while (!stack.empty()) {
      Step step = std::move(stack.back());
      stack.pop_back();
      const base::DictValue* item = Enter(step.id);
      if (!item) {
        continue;
      }
      const base::DictValue* data = item->FindDict("data");
      const base::DictValue* tab = data ? data->FindDict("tab") : nullptr;
      const bool list = data && data->FindDict("list");
      const bool split = data && data->FindDict("splitView");
      const std::string key = base::StrCat({"item:", step.id->GetString()});
      if (tab) {
        const std::optional<std::string> url = ImportUrl(tab->Find("savedURL"));
        if (!url) {
          ++plan_->skipped.bad_urls;
          Leave(*item, tab, ImportSkipReason::kAddress);
          continue;
        }
        if (nodes_ >= kMaxImportItems) {
          ++plan_->skipped.over_cap;
          Leave(*item, tab, ImportSkipReason::kLimit);
          continue;
        }
        ++nodes_;
        ImportNode node;
        node.key = key;
        node.parent_key = step.parent_key;
        node.url = *url;
        node.title = ImportTitle(tab->Find("savedTitle"));
        if (node.title.empty()) {
          node.title = ImportHost(*url);
        }
        const std::string rename = ImportTitle(item->Find("title"));
        if (!rename.empty()) {
          node.title_override = rename;
        }
        if (const auto it = split_index.find(step.split_key);
            it != split_index.end()) {
          found[it->second].keys.push_back(node.key);
        }
        out.push_back(std::move(node));
      } else if (list && mode == Mode::kPinned) {
        if (nodes_ >= kMaxImportItems) {
          ++plan_->skipped.over_cap;
          continue;
        }
        ++nodes_;
        ImportNode folder;
        folder.key = key;
        folder.parent_key = step.parent_key;
        folder.folder = true;
        folder.title = ImportTitle(item->Find("title"));
        if (folder.title.empty()) {
          folder.title = kUntitledFolderTitle;
        }
        const base::DictValue* look = data->FindDict("list")->FindDict("customInfo");
        if (std::optional<std::string> emoji = look ? EmojiOf(*look) : std::nullopt; emoji && IsOneEmoji(*emoji)) {
          folder.icon = std::move(emoji);
        }
        folder.collapsed = item->FindBool("isCollapsed").value_or(false) ||
                           item->FindBool("isExpanded") == false;
        out.push_back(std::move(folder));
        push(*item, key, std::string());
      } else if (split) {
        if (splits) {
          split_index.emplace(key, found.size());
          SidebarSplitPlan entry;
          const std::string* orientation =
              data->FindDict("splitView")->FindString("layoutOrientation");
          entry.stacked = orientation && *orientation == "vertical";
          SplitDetails detail;
          if (const base::ListValue* factors = data->FindDict("splitView")->FindList("itemWidthFactors")) {
            for (size_t i = 0; i + 1 < factors->size(); i += 2) {
              const std::optional<double> factor = (*factors)[i + 1].GetIfDouble();
              if ((*factors)[i].is_string() && factor && std::isfinite(*factor) && *factor > 0) {
                detail.factors["item:" + (*factors)[i].GetString()] = *factor;
              }
            }
          }
          if (const std::string* focus = data->FindDict("splitView")->FindString("focusItemID")) {
            detail.focused_key = "item:" + *focus;
          }
          found.push_back(std::move(entry));
          details.push_back(std::move(detail));
        }
        push(*item, step.parent_key, key);
      } else if (list) {
        push(*item, step.parent_key, std::string());
      } else {
        ++plan_->skipped.unsupported;
        Leave(*item, nullptr, ImportSkipReason::kKind);
      }
    }
    if (splits) {
      for (size_t i = 0; i < found.size(); ++i) {
        SidebarSplitPlan& entry = found[i];
        if (entry.keys.size() < 2) {
          continue;
        }
        entry.sizes = PaneSizes(entry.keys, details[i].factors);
        if (std::ranges::contains(entry.keys, details[i].focused_key)) {
          entry.focused_key = details[i].focused_key;
        }
        splits->push_back(std::move(entry));
      }
    }
    return out;
  }

 private:
  // Names an item that stays behind in the summary's list.
  void Leave(const base::DictValue& item, const base::DictValue* tab, ImportSkipReason reason) {
    const std::string* title = item.FindString("title");
    const std::string* page = tab ? tab->FindString("savedTitle") : nullptr;
    const std::string* url = tab ? tab->FindString("savedURL") : nullptr;
    const std::string empty;
    AddSkippedItem(plan_->skipped_items, title && !title->empty() ? *title : page ? *page : empty,
                   url ? *url : empty, reason);
  }

  // The item for an id, counting a missing one; null when it was already visited (a cycle).
  const base::DictValue* Enter(const base::Value* id) {
    const auto it = id && id->is_string() ? items_.find(id->GetString())
                                          : items_.end();
    if (it == items_.end()) {
      ++plan_->skipped.missing;
      return nullptr;
    }
    if (!visited_.insert(it->first).second) {
      ++plan_->skipped.cycles;
      return nullptr;
    }
    return it->second;
  }

  const raw_ref<SidebarPlan> plan_;
  std::map<std::string, raw_ptr<const base::DictValue>, std::less<>> items_;
  std::set<std::string, std::less<>> visited_;
  size_t nodes_ = 0;
};

// The container that holds the sidebar: of the ones with a `spaces` list, the one with the most `items` (the first of
// equals). A file can hold others before it (a small window's, an old stub with one empty space).
const base::DictValue* SpacesContainer(const base::ListValue& containers) {
  const base::DictValue* best = nullptr;
  size_t most = 0;
  for (const base::Value& value : containers) {
    const base::DictValue* container = value.GetIfDict();
    if (!container || !container->FindList("spaces")) {
      continue;
    }
    const base::ListValue* items = container->FindList("items");
    const size_t count = items ? items->size() : 0;
    if (!best || count > most) {
      best = container;
      most = count;
    }
  }
  return best;
}

}  // namespace

std::optional<ThemeColor> ThemeColorFromRgb(double red, double green, double blue) {
  if (!std::isfinite(red) || !std::isfinite(green) || !std::isfinite(blue)) {
    return std::nullopt;
  }
  const double r = std::clamp(red / 255, 0.0, 1.0);
  const double g = std::clamp(green / 255, 0.0, 1.0);
  const double b = std::clamp(blue / 255, 0.0, 1.0);
  const double max = std::max({r, g, b});
  const double min = std::min({r, g, b});
  const double d = max - min;
  const double l = (max + min) / 2;
  const double s = d == 0 ? 0 : d / (1 - std::abs(2 * l - 1));
  double h = 0;
  if (d != 0) {
    h = max == r   ? std::fmod((g - b) / d + 6, 6.0)
        : max == g ? (b - r) / d + 2
                   : (r - g) / d + 4;
  }
  ThemeColor color;
  color.h = Round3(std::min(360.0, h * 60));
  // The theme model wants h below 360.
  if (color.h >= 360) {
    color.h = 0;
  }
  color.s = Round3(std::min(1.0, s));
  return color;
}

SidebarSplitPlan::SidebarSplitPlan() = default;
SidebarSplitPlan::SidebarSplitPlan(const SidebarSplitPlan&) = default;
SidebarSplitPlan& SidebarSplitPlan::operator=(const SidebarSplitPlan&) = default;
SidebarSplitPlan::SidebarSplitPlan(SidebarSplitPlan&&) = default;
SidebarSplitPlan& SidebarSplitPlan::operator=(SidebarSplitPlan&&) = default;
SidebarSplitPlan::~SidebarSplitPlan() = default;

SidebarSpacePlan::SidebarSpacePlan() = default;
SidebarSpacePlan::SidebarSpacePlan(const SidebarSpacePlan&) = default;
SidebarSpacePlan& SidebarSpacePlan::operator=(const SidebarSpacePlan&) = default;
SidebarSpacePlan::SidebarSpacePlan(SidebarSpacePlan&&) = default;
SidebarSpacePlan& SidebarSpacePlan::operator=(SidebarSpacePlan&&) = default;
SidebarSpacePlan::~SidebarSpacePlan() = default;

SidebarProfilePlan::SidebarProfilePlan() = default;
SidebarProfilePlan::SidebarProfilePlan(const SidebarProfilePlan&) = default;
SidebarProfilePlan& SidebarProfilePlan::operator=(const SidebarProfilePlan&) =
    default;
SidebarProfilePlan::SidebarProfilePlan(SidebarProfilePlan&&) = default;
SidebarProfilePlan& SidebarProfilePlan::operator=(SidebarProfilePlan&&) =
    default;
SidebarProfilePlan::~SidebarProfilePlan() = default;

SidebarPlan::SidebarPlan() = default;
SidebarPlan::SidebarPlan(SidebarPlan&&) = default;
SidebarPlan& SidebarPlan::operator=(SidebarPlan&&) = default;
SidebarPlan::~SidebarPlan() = default;

SidebarPlan ParseSidebarFile(std::string_view text) {
  SidebarPlan plan;
  std::optional<base::Value> data = base::JSONReader::Read(
      text, base::JSON_PARSE_RFC, kMaxImportJsonDepth);
  const base::DictValue* sidebar =
      data && data->is_dict() ? data->GetDict().FindDict("sidebar") : nullptr;
  const base::ListValue* containers =
      sidebar ? sidebar->FindList("containers") : nullptr;
  const base::DictValue* main = containers ? SpacesContainer(*containers) : nullptr;
  if (!main) {
    plan.error = kSidebarUnsupported;
    return plan;
  }

  Parser parser(*main, plan);
  const base::DictValue no_info;
  std::map<std::string, size_t> profile_index;
  auto profile_for = [&](const std::string& key) -> SidebarProfilePlan& {
    auto [it, added] = profile_index.emplace(key, plan.profiles.size());
    if (added) {
      SidebarProfilePlan profile;
      profile.key = key;
      plan.profiles.push_back(std::move(profile));
    }
    return plan.profiles[it->second];
  };

  // This machine is the one the spaces' profiles name.
  std::string machine;
  for (const auto& [id, raw] : Pairs(main->Find("spaces"))) {
    if (!id->is_string() || !raw->is_dict()) {
      ++plan.skipped.unsupported;
      continue;
    }
    const base::DictValue& space = raw->GetDict();
    std::map<std::string, const base::Value*> container_ids;
    for (const auto& [kind, cid] : Pairs(space.Find("containerIDs"))) {
      if (kind->is_string()) {
        container_ids.emplace(kind->GetString(), cid);
      }
    }
    SidebarSpacePlan entry;
    entry.key = base::StrCat({"space:", id->GetString()});
    entry.profile_key = profile_for(ProfileKey(space.Find("profile"))).key;
    if (machine.empty()) {
      machine = MachineOf(space.Find("profile"));
    }
    if (const auto it = container_ids.find("pinned"); it != container_ids.end()) {
      entry.pinned = parser.Collect(it->second, Mode::kPinned, &entry.splits);
    }
    if (const auto it = container_ids.find("unpinned");
        it != container_ids.end()) {
      entry.today = parser.Collect(it->second, Mode::kToday, &entry.splits);
    }
    const base::DictValue* custom_info = space.FindDict("customInfo");
    const base::DictValue& info = custom_info ? *custom_info : no_info;
    entry.name = ImportTitle(space.Find("title"));
    entry.emoji = EmojiOf(info);
    if (!entry.emoji) {
      entry.symbol = SymbolOf(info);
    }
    entry.theme = ThemeOf(info.Find("windowTheme"));
    plan.spaces.push_back(std::move(entry));
  }
  // Favorites only for a profile a space uses, and only this machine's container: profile folders no space uses and
  // other machines' copies stay behind (10 folders on disk, 4 spaces, 4 profiles).
  for (const auto& [profile, cid] : Pairs(main->Find("topAppsContainerIDs"))) {
    const auto it = profile_index.find(ProfileKey(profile));
    const std::string other = MachineOf(profile);
    if (it == profile_index.end() ||
        (!machine.empty() && !other.empty() && other != machine)) {
      continue;
    }
    std::vector<ImportNode> favorites = parser.Collect(cid, Mode::kFavorites);
    SidebarProfilePlan& p = plan.profiles[it->second];
    for (ImportNode& node : favorites) {
      p.favorites.push_back(std::move(node));
    }
  }
  return plan;
}

void KeepSpaces(SidebarPlan& plan, const std::vector<std::string>& keys) {
  const std::set<std::string> kept(keys.begin(), keys.end());
  std::erase_if(plan.spaces, [&](const SidebarSpacePlan& s) { return !kept.contains(s.key); });
  std::set<std::string> profiles;
  for (const SidebarSpacePlan& s : plan.spaces) {
    profiles.insert(s.profile_key);
  }
  std::erase_if(plan.profiles, [&](const SidebarProfilePlan& p) { return !profiles.contains(p.key); });
}

SidebarArchive::SidebarArchive() = default;
SidebarArchive::SidebarArchive(SidebarArchive&&) = default;
SidebarArchive& SidebarArchive::operator=(SidebarArchive&&) = default;
SidebarArchive::~SidebarArchive() = default;

std::vector<double> PaneSizes(const std::vector<std::string>& keys, const std::map<std::string, double>& factors) {
  double total = 0;
  size_t known = 0;
  for (const std::string& key : keys) {
    if (const auto it = factors.find(key); it != factors.end()) {
      total += it->second;
      ++known;
    }
  }
  const size_t unknown = keys.size() - known;
  if (known == 0 || !std::isfinite(total) || (unknown > 0 && total >= 1)) {
    return {};
  }
  // The panes it leaves out share what the others leave of the whole.
  const double rest = unknown > 0 ? (1 - total) / static_cast<double>(unknown) : 0;
  const double whole = unknown > 0 ? 1 : total;
  std::vector<double> sizes;
  for (const std::string& key : keys) {
    const auto it = factors.find(key);
    sizes.push_back((it == factors.end() ? rest : it->second) / whole);
  }
  return sizes;
}

std::optional<int> ArchiveHoursFromName(std::string_view name) {
  static constexpr auto kNames = base::MakeFixedFlatMap<std::string_view, int>({
      {"twelveHours", 12},
      {"twentyFourHours", 24},
      {"sevenDays", 168},
      {"thirtyDays", 720},
      {"ninetyDays", 720},
      {"oneHundredEightyDays", 720},
  });
  const auto it = kNames.find(name);
  return it == kNames.end() ? std::nullopt : std::optional<int>(it->second);
}

SidebarSettings ParseSidebarSettings(base::span<const uint8_t> preferences, std::string_view windows) {
  SidebarSettings settings;
  if (!preferences.empty()) {
    ReadSidebarPreferences(preferences, settings);
  }
  const std::optional<base::Value> data = base::JSONReader::Read(windows, base::JSON_PARSE_RFC, kMaxImportJsonDepth);
  const base::DictValue* view =
      data && data->is_dict() ? data->GetDict().FindDict("sidebarViewPreferences") : nullptr;
  const std::optional<double> width = view ? view->FindDouble("sidebarWidth") : std::nullopt;
  if (width && std::isfinite(*width) && *width > 0) {
    // shell.lastSidebarWidth's own range.
    settings.sidebar_width = static_cast<int>(std::round(std::clamp(*width, 164.0, 500.0)));
  }
  return settings;
}

SidebarArchive ParseSidebarArchive(std::string_view text, int64_t now_ms, int64_t max_age_ms, size_t max_items) {
  // Its dates are seconds since 2001-01-01.
  constexpr int64_t kAppleEpochMs = 978'307'200'000;
  SidebarArchive out;
  const std::optional<base::Value> data = base::JSONReader::Read(text, base::JSON_PARSE_RFC, kMaxImportJsonDepth);
  const base::ListValue* items = data && data->is_dict() ? data->GetDict().FindList("items") : nullptr;
  if (!items) {
    out.unreadable = true;
    return out;
  }
  std::set<std::string> seen;
  for (const base::Value& value : *items) {
    const base::DictValue* entry = value.GetIfDict();
    const base::DictValue* item = entry ? entry->FindDict("sidebarItem") : nullptr;
    const base::DictValue* tab = item ? item->FindDictByDottedPath("data.tab") : nullptr;
    const std::string* id = item ? item->FindString("id") : nullptr;
    if (!tab || !id) {
      // Folders and other items: their tabs have entries of their own.
      continue;
    }
    const std::optional<double> seconds = entry->FindDouble("archivedAt");
    // Compared as doubles first: a hostile number has no int64_t.
    const double at = seconds ? *seconds * 1000 + static_cast<double>(kAppleEpochMs) : 0;
    if (!(at > static_cast<double>(now_ms - max_age_ms) && at <= static_cast<double>(now_ms))) {
      continue;
    }
    std::string title = ImportTitle(item->Find("title"));
    if (title.empty()) {
      title = ImportTitle(tab->Find("savedTitle"));
    }
    const std::optional<std::string> url = ImportUrl(tab->Find("savedURL"));
    if (!url) {
      const std::string* raw = tab->FindString("savedURL");
      // An empty new tab is nothing to miss.
      if (raw && !raw->empty() && !raw->starts_with("about:")) {
        ++out.skipped;
        AddSkippedItem(out.skipped_items, title, *raw, ImportSkipReason::kAddress);
      }
      continue;
    }
    if (!seen.insert(*id).second) {
      continue;
    }
    SidebarArchiveItem row;
    row.key = base::StrCat({"archive:", *id});
    if (const std::string* space = entry->FindStringByDottedPath("source.space._0")) {
      row.space_key = base::StrCat({"space:", *space});
    }
    row.url = *url;
    row.title = title.empty() ? ImportHost(*url) : std::move(title);
    row.archived_at = static_cast<int64_t>(at);
    const std::string* reason = entry->FindString("reason");
    row.automatic = reason && *reason == "auto";
    out.items.push_back(std::move(row));
  }
  LimitArchive(out.items, now_ms, max_age_ms, max_items, out.skipped, out.skipped_items);
  return out;
}

void LimitArchive(std::vector<SidebarArchiveItem>& items,
                  int64_t now_ms,
                  int64_t max_age_ms,
                  size_t max_items,
                  int& skipped,
                  std::vector<ImportSkippedItem>& skipped_items) {
  std::erase_if(items, [&](const SidebarArchiveItem& item) {
    return item.archived_at <= now_ms - max_age_ms || item.archived_at > now_ms;
  });
  std::ranges::stable_sort(items, std::ranges::greater(), &SidebarArchiveItem::archived_at);
  if (items.size() <= max_items) {
    return;
  }
  skipped += static_cast<int>(items.size() - max_items);
  for (size_t i = max_items; i < items.size(); ++i) {
    AddSkippedItem(skipped_items, items[i].title, items[i].url, ImportSkipReason::kLimit);
  }
  items.resize(max_items);
}

}  // namespace clu
