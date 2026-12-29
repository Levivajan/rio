// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/importer/clu_space_files.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <set>
#include <utility>
#include <vector>

#include "base/containers/fixed_flat_map.h"
#include "base/containers/span.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/strings/cstring_view.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversion_utils.h"
#include "clu/browser/importer/clu_chrome_bookmarks.h"
#include "clu/browser/importer/clu_chrome_history.h"
#include "clu/browser/importer/clu_firefox_files.h"
#include "clu/browser/importer/clu_import_rules.h"
#include "clu/browser/model/clu_tab_rules.h"
#include "clu/browser/spaces/clu_space_rules.h"
#include "sql/database.h"
#include "sql/statement.h"

namespace clu {

namespace {

// More spaces than Rio could hold anyway; the service refuses past its own cap.
constexpr size_t kMaxFileSpaces = 500;
constexpr char kYabFirstSpace[] = "00000000-0000-0000-0000-000000000001";
constexpr char kYabSharedTiles[] = "00000000-0000-0000-0000-000000000A11";
constexpr char kUntitledFolder[] = "Folder";

bool IsFile(const base::FilePath& path) {
  return base::PathExists(path) && !base::DirectoryExists(path) && !base::IsLink(path);
}

std::string Text(const base::DictValue& dict, std::string_view key) {
  const std::string* value = dict.FindString(key);
  return value ? *value : std::string();
}

// Some of these files write a switch as the string "true".
bool Flag(const base::DictValue& dict, std::string_view key) {
  const base::Value* value = dict.Find(key);
  return value && ((value->is_bool() && value->GetBool()) || (value->is_string() && value->GetString() == "true"));
}

// An id is a string, or {"rawValue": string}.
std::string IdOf(const base::Value* value) {
  if (value && value->is_string()) {
    return value->GetString();
  }
  const base::DictValue* dict = value ? value->GetIfDict() : nullptr;
  return dict ? Text(*dict, "rawValue") : std::string();
}

std::optional<base::Value> ReadJson(const base::FilePath& file) {
  std::string text;
  if (!IsFile(file) || !base::ReadFileToStringWithMaxSize(file, &text, kMaxSidebarBytes)) {
    return std::nullopt;
  }
  return base::JSONReader::Read(text, base::JSON_PARSE_RFC, kMaxImportJsonDepth);
}

std::optional<base::DictValue> ReadJsonDict(const base::FilePath& file) {
  std::optional<base::Value> value = ReadJson(file);
  return value && value->is_dict() ? std::optional<base::DictValue>(std::move(*value).TakeDict()) : std::nullopt;
}

std::optional<ThemeColor> HexColor(std::string_view hex) {
  if (hex.starts_with('#')) {
    hex.remove_prefix(1);
  }
  uint32_t rgb = 0;
  if (hex.size() != 6 || !base::HexStringToUInt(hex, &rgb)) {
    return std::nullopt;
  }
  return ThemeColorFromRgb((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF);
}

std::optional<double> Share(const base::Value* value) {
  const std::optional<double> number = value ? value->GetIfDouble() : std::nullopt;
  return number && std::isfinite(*number) ? std::optional<double>(std::clamp(*number, 0.0, 1.0)) : std::nullopt;
}

std::optional<SpaceTheme> ThemeFrom(std::vector<ThemeColor> colors,
                                    std::optional<double> intensity = std::nullopt,
                                    std::optional<double> grain = std::nullopt) {
  if (colors.empty()) {
    return std::nullopt;
  }
  SpaceTheme theme;
  colors.resize(std::min(colors.size(), kMaxThemeColors));
  theme.colors = std::move(colors);
  theme.intensity = intensity.value_or(kDefaultThemeIntensity);
  theme.grain = grain.value_or(0);
  return theme;
}

// A color of three channels under any of the names these files use, each 0 to 1.
std::optional<ThemeColor> UnitColor(const base::DictValue& color, const char* red, const char* green, const char* blue) {
  const std::optional<double> r = Share(color.Find(red));
  const std::optional<double> g = Share(color.Find(green));
  const std::optional<double> b = Share(color.Find(blue));
  return r && g && b ? ThemeColorFromRgb(*r * 255, *g * 255, *b * 255) : std::nullopt;
}

// An emoji, or the name of an SF Symbol as Rio's closest own one.
void SetIcon(SidebarSpacePlan& space, std::string_view icon) {
  if (IsOneEmoji(icon)) {
    space.emoji = std::string(icon);
  } else if (!icon.empty() && base::IsStringASCII(icon) && icon.find('/') == std::string_view::npos) {
    space.symbol = ClosestSpaceSymbol(icon);
  }
}

struct Page {
  std::string url;
  std::string title;
};
// The folders from the outermost down: id and name.
using Chain = std::vector<std::pair<std::string, std::string>>;

// Collects one space's rows. Pinned tabs come with the chain of folders they are in, in the file's order; a folder
// lands where its first tab is.
class SpaceRows {
 public:
  SpaceRows(SidebarPlan& plan, std::string prefix, std::string space_id)
      : plan_(plan), prefix_(std::move(prefix)), space_id_(std::move(space_id)) {}

  // The first of `pages` Rio can open is the tab's page; with none the tab is left out and named.
  std::optional<ImportNode> Tab(const std::string& id, const std::string& rename, const std::vector<Page>& pages) {
    for (const Page& page : pages) {
      const std::optional<std::string> url = ImportUrl(page.url);
      if (!url) {
        continue;
      }
      if (count_ >= kMaxImportItems) {
        ++plan_->skipped.over_cap;
        AddSkippedItem(plan_->skipped_items, page.title, page.url, ImportSkipReason::kLimit);
        return std::nullopt;
      }
      ++count_;
      ImportNode node;
      node.key = base::StrCat({prefix_, "/item:", id.empty() ? *url : id});
      node.url = *url;
      node.title = ImportTitle(page.title);
      if (node.title.empty()) {
        node.title = ImportHost(*url);
      }
      if (const std::string name = ImportTitle(rename); !name.empty()) {
        node.title_override = name;
      }
      return node;
    }
    for (const Page& page : pages) {
      // An empty new tab, or a page of the browser's own, is nothing to miss.
      if (!page.url.empty() && !page.url.starts_with("about:") && !page.url.starts_with("chrome:")) {
        ++plan_->skipped.bad_urls;
        AddSkippedItem(plan_->skipped_items, rename.empty() ? page.title : rename, page.url, ImportSkipReason::kAddress);
        break;
      }
    }
    return std::nullopt;
  }

  void AddPinned(ImportNode node, const Chain& chain) {
    Folder* at = &root_;
    std::string parent;
    for (const auto& [id, name] : chain) {
      auto it = std::ranges::find_if(at->entries, [&](const Entry& e) { return e.folder && e.folder->id == id; });
      if (it == at->entries.end()) {
        Entry entry;
        entry.folder = std::make_unique<Folder>();
        entry.folder->id = id;
        entry.node.key = base::StrCat({prefix_, "/folder:", space_id_, ":", id});
        entry.node.folder = true;
        entry.node.title = ImportTitle(name);
        if (entry.node.title.empty()) {
          entry.node.title = kUntitledFolder;
        }
        entry.node.parent_key = parent;
        at->entries.push_back(std::move(entry));
        it = std::prev(at->entries.end());
      }
      parent = it->node.key;
      at = it->folder.get();
    }
    node.parent_key = parent;
    Entry entry;
    entry.node = std::move(node);
    at->entries.push_back(std::move(entry));
  }

  // Preorder.
  std::vector<ImportNode> TakePinned() {
    std::vector<ImportNode> out;
    std::vector<Entry> stack;
    const auto push = [&stack](std::vector<Entry>& entries) {
      for (auto it = entries.rbegin(); it != entries.rend(); ++it) {
        stack.push_back(std::move(*it));
      }
      entries.clear();
    };
    push(root_.entries);
    while (!stack.empty()) {
      Entry entry = std::move(stack.back());
      stack.pop_back();
      out.push_back(std::move(entry.node));
      if (entry.folder) {
        push(entry.folder->entries);
      }
    }
    return out;
  }

 private:
  struct Folder;
  struct Entry {
    ImportNode node;
    std::unique_ptr<Folder> folder;
  };
  struct Folder {
    std::string id;
    std::vector<Entry> entries;
  };

  const raw_ref<SidebarPlan> plan_;
  const std::string prefix_;
  const std::string space_id_;
  Folder root_;
  size_t count_ = 0;
};

// The whole plan has one profile, the picked one.
SidebarProfilePlan& TheProfile(SidebarPlan& plan) {
  if (plan.profiles.empty()) {
    plan.profiles.emplace_back();
    plan.profiles.back().key = "default";
  }
  return plan.profiles.front();
}

void AddFavorite(SidebarPlan& plan, ImportNode node) {
  std::vector<ImportNode>& favorites = TheProfile(plan).favorites;
  if (std::ranges::none_of(favorites, [&](const ImportNode& n) {
        return n.url == node.url && n.source_container == node.source_container;
      })) {
    favorites.push_back(std::move(node));
  }
}

SidebarSpacePlan NewSpace(std::string_view key_profile, const std::string& id, std::string_view name) {
  SidebarSpacePlan space;
  space.key = base::StrCat({"space:", key_profile, "/", id});
  space.profile_key = "default";
  space.name = ImportTitle(name);
  return space;
}

SidebarPlan Failed(const char* error) {
  SidebarPlan plan;
  plan.error = error;
  return plan;
}

// The dictionaries of a list by their id.
std::map<std::string, const base::DictValue*> ById(const base::ListValue* list) {
  std::map<std::string, const base::DictValue*> out;
  if (list) {
    for (const base::Value& value : *list) {
      const base::DictValue* dict = value.GetIfDict();
      if (const std::string id = dict ? IdOf(dict->Find("id")) : std::string(); !id.empty()) {
        out.emplace(id, dict);
      }
    }
  }
  return out;
}

// The folders above and including `id`, outermost first. A loop in a damaged file ends the walk. `flat` answers true
// for a group that isn't a folder of its own.
Chain FolderChain(std::string id,
                  const std::map<std::string, const base::DictValue*>& folders,
                  const char* parent_key,
                  const char* name_key,
                  bool (*flat)(const base::DictValue&) = nullptr) {
  Chain out;
  std::set<std::string> seen;
  while (!id.empty() && seen.insert(id).second) {
    const auto it = folders.find(id);
    if (it == folders.end()) {
      break;
    }
    if (!flat || !flat(*it->second)) {
      out.emplace_back(id, Text(*it->second, name_key));
    }
    id = IdOf(it->second->Find(parent_key));
  }
  std::ranges::reverse(out);
  return out;
}

// A database copied out of the other browser's folder and opened, or null. The copy goes with it.
struct CopiedStore {
  base::ScopedTempDir dir;
  sql::Database db{sql::Database::Tag("CluModel")};
};

std::unique_ptr<CopiedStore> OpenStore(const base::FilePath& file, const base::FilePath& temp_root) {
  auto store = std::make_unique<CopiedStore>();
  if (temp_root.empty() || !IsFile(file) || !base::CreateDirectory(temp_root) ||
      !store->dir.CreateUniqueTempDirUnderPath(temp_root)) {
    return nullptr;
  }
  const base::FilePath copy = store->dir.GetPath().Append(file.BaseName());
  if (!CopyImportDatabase(file, copy)) {
    return nullptr;
  }
  store->db.set_error_callback(base::BindRepeating([](int, sql::Statement*) {}));
  return store->db.Open(copy) ? std::move(store) : nullptr;
}

// Zen --------------------------------------------------------------------------

std::optional<SpaceTheme> ZenTheme(const base::DictValue* theme) {
  const base::ListValue* dots = theme ? theme->FindList("gradientColors") : nullptr;
  if (!dots) {
    return std::nullopt;
  }
  std::vector<ThemeColor> colors;
  for (const base::Value& value : *dots) {
    const base::DictValue* dot = value.GetIfDict();
    const base::Value* c = dot ? dot->Find("c") : nullptr;
    std::optional<ThemeColor> color;
    if (c && c->is_list() && c->GetList().size() >= 3) {
      const base::ListValue& rgb = c->GetList();
      if (rgb[0].GetIfDouble() && rgb[1].GetIfDouble() && rgb[2].GetIfDouble()) {
        color = ThemeColorFromRgb(*rgb[0].GetIfDouble(), *rgb[1].GetIfDouble(), *rgb[2].GetIfDouble());
      }
    } else if (c && c->is_string()) {
      color = HexColor(c->GetString());
    }
    if (color) {
      colors.push_back(*color);
    }
  }
  return ThemeFrom(std::move(colors), Share(theme->Find("opacity")), Share(theme->Find("texture")));
}

std::vector<Page> ZenPages(const base::DictValue& tab, bool pinned) {
  std::vector<Page> pages;
  const auto add = [&pages](const base::DictValue* entry) {
    if (entry) {
      pages.push_back({Text(*entry, "url"), Text(*entry, "title")});
    }
  };
  if (pinned) {
    if (const base::DictValue* state = tab.FindDict("_zenPinnedInitialState")) {
      add(state->FindDict("entry"));
    }
  }
  const base::ListValue* entries = tab.FindList("entries");
  if (entries && !entries->empty()) {
    // Counted from 1.
    const int size = static_cast<int>(std::min<size_t>(entries->size(), 1'000'000));
    const int index = std::clamp(tab.FindInt("index").value_or(size), 1, size) - 1;
    add((*entries)[static_cast<size_t>(index)].GetIfDict());
  }
  return pages;
}

// The spaces of older versions, which had a table for them.
base::ListValue ZenSpaceTable(const base::FilePath& profile, const base::FilePath& temp_root) {
  base::ListValue out;
  std::unique_ptr<CopiedStore> store = OpenStore(profile.Append("places.sqlite"), temp_root);
  if (!store || !store->db.DoesTableExist("zen_workspaces")) {
    return out;
  }
  const bool themed = store->db.DoesColumnExist("zen_workspaces", "theme_colors");
  sql::Statement s(store->db.GetUniqueStatement(
      themed ? base::cstring_view("SELECT uuid, name, icon, theme_colors, theme_opacity, theme_texture FROM "
                                  "zen_workspaces ORDER BY position")
             : base::cstring_view("SELECT uuid, name, icon FROM zen_workspaces ORDER BY position")));
  std::map<std::string, int> containers;
  if (store->db.DoesColumnExist("zen_workspaces", "container_id")) {
    sql::Statement c(store->db.GetUniqueStatement(
        "SELECT uuid, container_id FROM zen_workspaces WHERE container_id > 0"));
    while (c.is_valid() && c.Step() && containers.size() < kMaxFileSpaces) {
      containers[c.ColumnString(0)] = c.ColumnInt(1);
    }
  }
  while (s.is_valid() && s.Step() && out.size() < kMaxFileSpaces) {
    base::DictValue space;
    space.Set("uuid", s.ColumnString(0));
    space.Set("name", s.ColumnString(1));
    space.Set("icon", s.ColumnString(2));
    space.Set("position", static_cast<int>(out.size()));
    if (const auto it = containers.find(s.ColumnString(0)); it != containers.end()) {
      space.Set("containerTabId", it->second);
    }
    if (themed) {
      std::optional<base::Value> colors =
          base::JSONReader::Read(s.ColumnString(3), base::JSON_PARSE_RFC, kMaxImportJsonDepth);
      if (colors && colors->is_list()) {
        space.Set("theme", base::DictValue()
                               .Set("gradientColors", std::move(*colors))
                               .Set("opacity", s.ColumnDouble(4))
                               .Set("texture", s.ColumnDouble(5)));
      }
    }
    out.Append(std::move(space));
  }
  return out;
}

std::optional<base::DictValue> ReadMozJson(const base::FilePath& file) {
  std::string data;
  if (!IsFile(file) || !base::ReadFileToStringWithMaxSize(file, &data, kMaxSessionBytes)) {
    return std::nullopt;
  }
  const std::optional<std::string> text = DecodeMozLz4(base::as_byte_span(data));
  std::optional<base::Value> value =
      text ? base::JSONReader::Read(*text, base::JSON_PARSE_RFC, kMaxImportJsonDepth) : std::nullopt;
  return value && value->is_dict() ? std::optional<base::DictValue>(std::move(*value).TakeDict()) : std::nullopt;
}

SidebarPlan ReadZen(const base::FilePath& profile, std::string_view key_profile, const base::FilePath& temp_root) {
  const std::vector<SidebarContainerPlan> containers = ReadFirefoxContainers(profile);
  for (const char* name : {"zen-sessions.jsonlz4", "zen-sessions-backup/clean.jsonlz4"}) {
    std::optional<base::DictValue> session = ReadMozJson(profile.Append(name));
    const base::ListValue* spaces = session ? session->FindList("spaces") : nullptr;
    if (spaces && !spaces->empty()) {
      return ParseZenSpaces(*session, key_profile, containers);
    }
  }
  // Firefox's session store with the same fields per window; every window holds the pinned tabs, so each comes once.
  const std::optional<base::FilePath> file = FirefoxSessionFile(profile);
  std::optional<base::DictValue> store = file ? ReadMozJson(*file) : std::nullopt;
  base::DictValue session;
  base::ListValue tabs;
  std::set<std::string> seen;
  if (base::ListValue* windows = store ? store->FindList("windows") : nullptr) {
    for (base::Value& value : *windows) {
      base::DictValue* window = value.GetIfDict();
      if (!window) {
        continue;
      }
      for (const char* key : {"spaces", "folders"}) {
        if (base::ListValue* list = window->FindList(key); list && !list->empty() && !session.contains(key)) {
          session.Set(key, std::move(*list));
        }
      }
      if (base::ListValue* list = window->FindList("tabs")) {
        for (base::Value& tab : *list) {
          if (!tab.is_dict()) {
            continue;
          }
          std::string id = Text(tab.GetDict(), "zenSyncId");
          if (id.empty()) {
            id = Text(tab.GetDict(), "zenPinnedId");
          }
          if (id.empty() || seen.insert(id).second) {
            tabs.Append(std::move(tab));
          }
        }
      }
    }
  }
  if (!session.contains("spaces")) {
    session.Set("spaces", ZenSpaceTable(profile, temp_root));
  }
  if (session.FindList("spaces")->empty()) {
    return Failed(kSidebarUnsupported);
  }
  session.Set("tabs", std::move(tabs));
  return ParseZenSpaces(session, key_profile, containers);
}

// Yab --------------------------------------------------------------------------

std::string YabFolder(const base::FilePath& support, const std::string& receipt, const std::string& id) {
  const std::optional<base::DictValue> named = ReadJsonDict(support.Append("ChromiumProfiles").Append(receipt));
  for (const std::string& name : {named ? Text(*named, "physical") : std::string(), id}) {
    // A folder name made from the file never leaves the data folder.
    if (name.empty() || name.find_first_of("/\\.") != std::string::npos) {
      continue;
    }
    const std::string folder = base::StrCat({"space-", base::ToUpperASCII(name)});
    if (base::DirectoryExists(support.Append("Chromium").Append(folder))) {
      return folder;
    }
  }
  return "Default";
}

SidebarPlan ReadYab(const base::FilePath& support, std::string_view profile_dir, std::string_view key_profile) {
  base::ListValue spaces;
  if (std::optional<base::Value> file = ReadJson(support.Append("spaces.json")); file && file->is_list()) {
    spaces = std::move(*file).TakeList();
  } else if (IsFile(support.Append("spaces.json"))) {
    return Failed(kSidebarUnsupported);
  }
  if (spaces.empty()) {
    spaces.Append(base::DictValue().Set("id", kYabFirstSpace).Set("name", "Personal").Set("icon", "🏠"));
  }
  std::map<std::string, base::DictValue> sessions;
  std::map<std::string, std::string> folder_of;
  const auto load = [&](const std::string& id) {
    if (id.empty() || id.find_first_of("/\\.") != std::string::npos || sessions.contains(id)) {
      return;
    }
    const std::string file = id == kYabFirstSpace ? "session.json" : base::StrCat({"session-", id, ".json"});
    sessions.emplace(id, ReadJsonDict(support.Append(file)).value_or(base::DictValue()));
  };
  const std::string shared = YabFolder(support, base::StrCat({kYabFirstSpace, "-shared.json"}), kYabFirstSpace);
  for (const base::Value& value : spaces) {
    const base::DictValue* space = value.GetIfDict();
    const std::string id = space ? base::ToUpperASCII(Text(*space, "id")) : std::string();
    if (id.empty() || folder_of.size() >= kMaxFileSpaces) {
      continue;
    }
    load(id);
    std::string own = base::ToUpperASCII(Text(*space, "signInWith"));
    if (own.empty()) {
      own = id;
    }
    folder_of.emplace(id, Flag(*space, "ownSignIns") && own.find_first_of("/\\.") == std::string::npos
                              ? YabFolder(support, base::StrCat({own, "-named.json"}), own)
                              : shared);
  }
  load(kYabSharedTiles);
  return ParseYabSpaces(spaces, sessions, folder_of, profile_dir, key_profile);
}

std::optional<SpaceTheme> YabTheme(const base::DictValue* paint) {
  if (!paint) {
    return std::nullopt;
  }
  static constexpr auto kSwatches = base::MakeFixedFlatMap<std::string_view, std::string_view>({
      {"gray", "E3E3E5"},
      {"paper", "ECEAE4"},
      {"coral", "F2837C"},
      {"peach", "F5BB8C"},
      {"sage", "A8C3A0"},
      {"sky", "8DB6E6"},
      {"lavender", "B6A6E6"},
      {"rose", "EEA2C4"},
      {"graphite", "3B3B3E"},
      {"plain", "FFFFFF"},
  });
  std::vector<ThemeColor> colors;
  if (const base::ListValue* own = paint->FindList("colors")) {
    for (const base::Value& value : *own) {
      if (const std::optional<ThemeColor> color = value.is_string() ? HexColor(value.GetString()) : std::nullopt) {
        colors.push_back(*color);
      }
    }
  }
  if (colors.empty()) {
    const auto swatch = kSwatches.find(Text(*paint, "swatch"));
    if (const std::optional<ThemeColor> color =
            HexColor(swatch == kSwatches.end() ? std::string_view(Text(*paint, "color")) : swatch->second)) {
      colors.push_back(*color);
    }
  }
  return ThemeFrom(std::move(colors), std::nullopt, Share(paint->Find("grainAmount")));
}

// Ardia ------------------------------------------------------------------------

std::optional<SpaceTheme> ArdiaTheme(const base::DictValue& profile) {
  static constexpr auto kSwatches = base::MakeFixedFlatMap<std::string_view, std::string_view>({
      {"plum", "C07A98"},
      {"blue", "4691C3"},
      {"purple", "7873AF"},
      {"pink", "D37B8B"},
      {"red", "C1575C"},
      {"orange", "D87249"},
      {"yellow", "E3AC38"},
      {"green", "3EB489"},
      {"neutral", "8E8E93"},
  });
  const base::DictValue* theme = profile.FindDict("theme");
  const base::ListValue* stops = theme ? theme->FindList("stops") : nullptr;
  std::vector<ThemeColor> colors;
  if (stops) {
    for (const base::Value& value : *stops) {
      const base::DictValue* color = value.is_dict() ? value.GetDict().FindDict("color") : nullptr;
      if (const std::optional<ThemeColor> c = color ? UnitColor(*color, "r", "g", "b") : std::nullopt) {
        colors.push_back(*c);
      }
    }
  }
  if (!colors.empty()) {
    return ThemeFrom(std::move(colors), Share(theme->Find("intensity")), Share(theme->Find("grain")));
  }
  const auto swatch = kSwatches.find(Text(profile, "color"));
  if (const std::optional<ThemeColor> c = swatch == kSwatches.end() ? std::nullopt : HexColor(swatch->second)) {
    colors.push_back(*c);
  }
  return ThemeFrom(std::move(colors));
}

// Crest ------------------------------------------------------------------------

std::optional<SpaceTheme> CrestTheme(const base::DictValue& space) {
  static constexpr auto kSwatches = base::MakeFixedFlatMap<std::string_view, std::string_view>({
      {"indigo", "4A4094"},
      {"orange", "D94533"},
      {"rose", "B8406B"},
      {"teal", "1F7D85"},
  });
  const base::DictValue* branding = space.FindDict("branding");
  std::vector<ThemeColor> colors;
  if (const base::ListValue* list = branding ? branding->FindList("colors") : nullptr) {
    for (const base::Value& value : *list) {
      if (const std::optional<ThemeColor> c =
              value.is_dict() ? UnitColor(value.GetDict(), "red", "green", "blue") : std::nullopt) {
        colors.push_back(*c);
      }
    }
  }
  if (!colors.empty()) {
    return ThemeFrom(std::move(colors), std::nullopt, Share(branding->Find("textureStrength")));
  }
  const auto swatch = kSwatches.find(Text(space, "accent"));
  if (const std::optional<ThemeColor> c = swatch == kSwatches.end() ? std::nullopt : HexColor(swatch->second)) {
    colors.push_back(*c);
  }
  return ThemeFrom(std::move(colors));
}

SidebarPlan ReadCrest(const base::FilePath& support,
                      std::string_view profile_dir,
                      std::string_view key_profile,
                      const base::FilePath& temp_root) {
  std::unique_ptr<CopiedStore> store = OpenStore(support.Append("ControlPlane").Append("session.sqlite"), temp_root);
  if (!store) {
    return Failed(kSidebarUnreadable);
  }
  sql::Statement s(store->db.GetUniqueStatement("SELECT data FROM checkpoint WHERE part = 'core'"));
  if (!s.is_valid() || !s.Step()) {
    return Failed(kSidebarUnsupported);
  }
  const std::optional<base::Value> core =
      base::JSONReader::Read(s.ColumnString(0), base::JSON_PARSE_RFC, kMaxImportJsonDepth);
  return core && core->is_dict() ? ParseCrestSpaces(core->GetDict(), profile_dir, key_profile)
                                 : Failed(kSidebarUnsupported);
}

// Phi --------------------------------------------------------------------------

// The store of the account used last: each account, and the signed-out one, has its own.
std::optional<base::FilePath> PhiStore(const base::FilePath& data) {
  std::optional<base::FilePath> newest;
  base::Time at;
  base::FileEnumerator users(data.Append("Phi").Append("users"), /*recursive=*/false, base::FileEnumerator::DIRECTORIES);
  for (base::FilePath user = users.Next(); !user.empty(); user = users.Next()) {
    const base::FilePath store = user.Append("localDB").Append("LocalStore.sqlite");
    if (!IsFile(store)) {
      continue;
    }
    base::Time changed;
    for (const base::FilePath& file : {store, base::FilePath(store.value() + "-wal")}) {
      base::File::Info info;
      if (base::GetFileInfo(file, &info)) {
        changed = std::max(changed, info.last_modified);
      }
    }
    if (!newest || changed > at) {
      newest = store;
      at = changed;
    }
  }
  return newest;
}

struct PhiRow {
  int64_t id = 0;
  int64_t type = 0;
  std::string url;
  std::string title;
  std::string rename;
  std::string second_url;
  std::string second_title;
  std::string space_id;
  std::string profile_id;
  bool dormant = false;
};

SidebarPlan ReadPhi(const base::FilePath& data,
                    std::string_view profile_dir,
                    std::string_view key_profile,
                    const base::FilePath& temp_root) {
  const std::optional<base::FilePath> file = PhiStore(data);
  std::unique_ptr<CopiedStore> store = file ? OpenStore(*file, temp_root) : nullptr;
  if (!store) {
    return Failed(kSidebarUnreadable);
  }
  sql::Database& db = store->db;
  sql::Statement rows(db.GetUniqueStatement(
      "SELECT Z_PK, ZTYPE, ZURL, ZTITLE, ZOVERRIDETITLE, ZSECONDARYURL, ZSECONDARYTITLE, ZSPACEID, ZPROFILEID, "
      "ZISPINNEDTABDORMANT, ZPARENT FROM ZTABDATAMODEL ORDER BY ZINDEX, Z_PK LIMIT ?"));
  sql::Statement spaces(db.GetUniqueStatement(
      "SELECT ZSPACEID, ZNAME, ZICONNAME, ZCOLORHEX, ZPROFILEID, ZBOOKMARKROOT FROM ZSPACEMODEL "
      "ORDER BY ZSORTORDER, Z_PK LIMIT ?"));
  if (!rows.is_valid() || !spaces.is_valid()) {
    return Failed(kSidebarUnsupported);
  }
  rows.BindInt64(0, static_cast<int64_t>(kMaxImportItems) * 4);
  spaces.BindInt64(0, static_cast<int64_t>(kMaxFileSpaces));
  std::map<int64_t, std::vector<PhiRow>> children;
  std::vector<PhiRow> tiles;
  // A space without a named root has the one folder with its id and no parent.
  std::map<std::string, int64_t> roots;
  while (rows.Step()) {
    PhiRow row;
    row.id = rows.ColumnInt64(0);
    row.type = rows.ColumnInt64(1);
    row.url = rows.ColumnString(2);
    row.title = rows.ColumnString(3);
    row.rename = rows.ColumnString(4);
    row.second_url = rows.ColumnString(5);
    row.second_title = rows.ColumnString(6);
    row.space_id = rows.ColumnString(7);
    row.profile_id = rows.ColumnString(8);
    row.dormant = rows.ColumnBool(9);
    const int64_t parent = rows.ColumnInt64(10);
    if (row.type == 1) {
      if (!row.dormant) {
        tiles.push_back(std::move(row));
      }
    } else if (parent == 0) {
      if (row.type == 3 && !row.space_id.empty()) {
        roots.emplace(row.space_id, row.id);
      }
    } else {
      children[parent].push_back(std::move(row));
    }
  }
  // Whose the tiles are: a space's own, a profile's (the default), or everyone's. The rest are backups.
  std::string scope = "profile";
  if (db.DoesTableExist("ZBROWSERDATASETTINGSMODEL")) {
    sql::Statement s(db.GetUniqueStatement("SELECT ZPINNEDTABSCOPERAWVALUE FROM ZBROWSERDATASETTINGSMODEL LIMIT 1"));
    if (s.is_valid() && s.Step() && !s.ColumnString(0).empty()) {
      scope = s.ColumnString(0);
    }
  }

  SidebarPlan plan;
  TheProfile(plan);
  while (spaces.Step()) {
    const std::string id = spaces.ColumnString(0);
    const std::string name = spaces.ColumnString(1);
    const std::string icon = spaces.ColumnString(2);
    const std::string color = spaces.ColumnString(3);
    std::string profile = spaces.ColumnString(4);
    if (profile.empty()) {
      profile = "Default";
    }
    // An agent's own space, a robot with a number in grey or any name in purple, isn't the user's.
    const bool agents = icon == "emoji:1F916" && (color == "#5856D6" || (color == "#8E8E93" && name.starts_with('R')));
    if (id.empty() || profile != profile_dir || agents) {
      continue;
    }
    SidebarSpacePlan space = NewSpace(key_profile, id, name);
    if (icon.starts_with("emoji:")) {
      std::string emoji;
      for (std::string_view part :
           base::SplitStringPiece(std::string_view(icon).substr(6), "-", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY)) {
        uint32_t code = 0;
        if (base::HexStringToUInt(part, &code) && base::IsValidCodepoint(code)) {
          base::WriteUnicodeCharacter(static_cast<base_icu::UChar32>(code), &emoji);
        }
      }
      SetIcon(space, emoji);
    }
    if (const std::optional<ThemeColor> c = HexColor(color)) {
      space.theme = ThemeFrom({*c});
    }
    SpaceRows out(plan, std::string(key_profile), id);
    int64_t root = spaces.ColumnInt64(5);
    if (root == 0) {
      const auto it = roots.find(id);
      root = it == roots.end() ? 0 : it->second;
    }
    // Depth first in order; a folder's children are taken once, so a loop ends.
    std::vector<std::pair<PhiRow, Chain>> stack;
    const auto push = [&](int64_t parent, const Chain& chain) {
      if (auto node = children.extract(parent)) {
        for (auto it = node.mapped().rbegin(); it != node.mapped().rend(); ++it) {
          stack.emplace_back(std::move(*it), chain);
        }
      }
    };
    push(root, {});
    while (!stack.empty()) {
      auto [row, chain] = std::move(stack.back());
      stack.pop_back();
      const std::string row_id = base::NumberToString(row.id);
      if (row.type == 3) {
        chain.emplace_back(row_id, row.title);
        push(row.id, chain);
        continue;
      }
      // A split's second page is a tab after the first.
      if (std::optional<ImportNode> node = out.Tab(row_id, row.rename, {{row.url, row.title}})) {
        out.AddPinned(std::move(*node), chain);
      }
      if (!row.second_url.empty()) {
        if (std::optional<ImportNode> node =
                out.Tab(row_id + ":2", std::string(), {{row.second_url, row.second_title}})) {
          out.AddPinned(std::move(*node), chain);
        }
      }
    }
    space.pinned = out.TakePinned();
    for (const PhiRow& row : tiles) {
      const bool mine = scope == "space" ? row.space_id == id
                        : scope == "app" ? row.space_id.empty() && row.profile_id.empty()
                                         : row.space_id.empty() && row.profile_id == profile_dir;
      if (!mine) {
        continue;
      }
      if (std::optional<ImportNode> node =
              out.Tab("tile:" + base::NumberToString(row.id), row.rename, {{row.url, row.title}})) {
        AddFavorite(plan, std::move(*node));
      }
    }
    plan.spaces.push_back(std::move(space));
  }
  return plan;
}

base::FilePath SupportDir(const base::FilePath& root, const ImportSource& source) {
  // These keep their sidebar beside the Chromium folder, not in it.
  return ImportSourceDir(root, source).DirName();
}

}  // namespace

bool SpacesHoldOpenTabs(const ImportSource& source) {
  return std::string_view(source.key) != "phi";
}

bool HasBrowserSpaces(const base::FilePath& root, const ImportSource& source, const base::FilePath& profile) {
  const std::string_view key = source.key;
  if (key == "zen") {
    return IsFile(profile.Append("zen-sessions.jsonlz4")) || FirefoxSessionFile(profile).has_value();
  }
  if (key == "yab") {
    return IsFile(SupportDir(root, source).Append("spaces.json")) ||
           IsFile(SupportDir(root, source).Append("session.json"));
  }
  if (key == "ardia") {
    return IsFile(SupportDir(root, source).Append("session.json"));
  }
  if (key == "crest") {
    return IsFile(SupportDir(root, source).Append("ControlPlane").Append("session.sqlite"));
  }
  return key == "phi" && PhiStore(ImportSourceDir(root, source)).has_value();
}

SidebarPlan ReadBrowserSpaces(const base::FilePath& root,
                              const ImportSource& source,
                              const base::FilePath& profile,
                              std::string_view key_profile,
                              const base::FilePath& temp_root) {
  const std::string_view key = source.key;
  const std::string dir = profile.BaseName().AsUTF8Unsafe();
  if (key == "zen") {
    return ReadZen(profile, key_profile, temp_root);
  }
  if (key == "yab") {
    return ReadYab(SupportDir(root, source), dir, key_profile);
  }
  if (key == "ardia") {
    const std::optional<base::DictValue> session = ReadJsonDict(SupportDir(root, source).Append("session.json"));
    return session ? ParseArdiaSpaces(*session, dir, key_profile) : Failed(kSidebarUnreadable);
  }
  if (key == "crest") {
    return ReadCrest(SupportDir(root, source), dir, key_profile, temp_root);
  }
  if (key == "phi") {
    return ReadPhi(ImportSourceDir(root, source), dir, key_profile, temp_root);
  }
  return Failed(kSidebarUnsupported);
}

SidebarPlan ParseZenSpaces(const base::DictValue& session,
                           std::string_view key_profile,
                           std::vector<SidebarContainerPlan> containers) {
  const base::ListValue* list = session.FindList("spaces");
  if (!list || list->empty()) {
    return Failed(kSidebarUnsupported);
  }
  SidebarPlan plan;
  TheProfile(plan);
  std::set<int> used;
  // The container a space or a tab names, or 0 for none Rio knows of.
  const auto container_of = [&](const base::DictValue& dict, std::string_view key) {
    const int id = dict.FindInt(key).value_or(0);
    if (!std::ranges::contains(containers, id, &SidebarContainerPlan::id)) {
      return 0;
    }
    used.insert(id);
    return id;
  };
  std::vector<std::pair<double, const base::DictValue*>> ordered;
  for (const base::Value& value : *list) {
    if (const base::DictValue* space = value.GetIfDict(); space && ordered.size() < kMaxFileSpaces) {
      ordered.emplace_back(space->FindDouble("position").value_or(0), space);
    }
  }
  std::ranges::stable_sort(ordered, {}, [](const auto& s) { return s.first; });
  std::map<std::string, size_t> index;
  std::vector<std::unique_ptr<SpaceRows>> rows;
  for (const auto& [position, space] : ordered) {
    const std::string id = Text(*space, "uuid");
    if (!index.emplace(id, plan.spaces.size()).second) {
      continue;
    }
    SidebarSpacePlan entry = NewSpace(key_profile, id, Text(*space, "name"));
    // An emoji, or the path of an icon file.
    SetIcon(entry, Text(*space, "icon"));
    entry.theme = ZenTheme(space->FindDict("theme"));
    entry.source_container = container_of(*space, "containerTabId");
    plan.spaces.push_back(std::move(entry));
    rows.push_back(std::make_unique<SpaceRows>(plan, std::string(key_profile), id));
  }
  if (plan.spaces.empty()) {
    return Failed(kSidebarUnsupported);
  }
  const std::map<std::string, const base::DictValue*> folders = ById(session.FindList("folders"));
  if (const base::ListValue* tabs = session.FindList("tabs")) {
    for (const base::Value& value : *tabs) {
      const base::DictValue* tab = value.GetIfDict();
      if (!tab || Flag(*tab, "zenIsEmpty") || Flag(*tab, "zenIsGlance")) {
        continue;
      }
      const auto it = index.find(Text(*tab, "zenWorkspace"));
      const size_t at = it == index.end() ? 0 : it->second;
      const bool essential = Flag(*tab, "zenEssential");
      // A split view is a group in a folder; its tabs go into that folder.
      const Chain chain = FolderChain(IdOf(tab->Find("groupId")), folders, "parentId", "name",
                                      [](const base::DictValue& f) { return Flag(f, "splitViewGroup"); });
      const bool pinned = Flag(*tab, "pinned") || !chain.empty();
      std::string id = Text(*tab, "zenSyncId");
      if (id.empty()) {
        id = Text(*tab, "zenPinnedId");
      }
      std::optional<ImportNode> node = rows[at]->Tab(id, Text(*tab, "zenStaticLabel"), ZenPages(*tab, pinned || essential));
      if (!node) {
        continue;
      }
      node->source_container = container_of(*tab, "userContextId");
      if (essential) {
        AddFavorite(plan, std::move(*node));
      } else if (pinned) {
        rows[at]->AddPinned(std::move(*node), chain);
      } else {
        plan.spaces[at].today.push_back(std::move(*node));
      }
    }
  }
  for (size_t i = 0; i < rows.size(); ++i) {
    plan.spaces[i].pinned = rows[i]->TakePinned();
  }
  std::erase_if(containers, [&](const SidebarContainerPlan& c) { return !used.contains(c.id); });
  plan.containers = std::move(containers);
  return plan;
}

SidebarPlan ParseYabSpaces(const base::ListValue& spaces,
                           const std::map<std::string, base::DictValue>& sessions,
                           const std::map<std::string, std::string>& folder_of,
                           std::string_view profile_dir,
                           std::string_view key_profile) {
  SidebarPlan plan;
  TheProfile(plan);
  const auto take = [&](const std::string& id, SidebarSpacePlan* space) {
    const auto session = sessions.find(id);
    const base::ListValue* tabs = session == sessions.end() ? nullptr : session->second.FindList("tabs");
    if (!tabs) {
      return;
    }
    SpaceRows rows(plan, std::string(key_profile), id);
    for (const base::Value& value : *tabs) {
      const base::DictValue* tab = value.GetIfDict();
      if (!tab) {
        continue;
      }
      const bool tile = !Text(*tab, "pin").empty();
      const bool kept = Flag(*tab, "kept");
      if (!tile && !space) {
        continue;
      }
      std::vector<Page> pages;
      if (tile || kept) {
        pages.push_back({Text(*tab, "home"), Text(*tab, "homeTitle")});
      }
      pages.push_back({Text(*tab, "url"), Text(*tab, "title")});
      // Its entries have no id: the space, the kind and the page tell a row again.
      const std::string row_id =
          base::StrCat({id, tile ? ":tile:" : kept ? ":kept:" : ":today:", pages.front().url.empty() ? pages.back().url
                                                                                                    : pages.front().url});
      std::optional<ImportNode> node = rows.Tab(row_id, Text(*tab, "name"), pages);
      if (!node) {
        continue;
      }
      if (tile) {
        AddFavorite(plan, std::move(*node));
        continue;
      }
      if (!kept) {
        space->today.push_back(std::move(*node));
        continue;
      }
      Chain chain;
      if (const std::string folder = Text(*tab, "folder"); !folder.empty()) {
        if (const base::ListValue* path = tab->FindList("folderPath")) {
          for (const base::Value& step : *path) {
            if (step.is_dict() && !Text(step.GetDict(), "id").empty()) {
              chain.emplace_back(Text(step.GetDict(), "id"), Text(step.GetDict(), "name"));
            }
          }
        }
        chain.emplace_back(folder, Text(*tab, "folderName"));
      }
      rows.AddPinned(std::move(*node), chain);
    }
    if (space) {
      space->pinned = rows.TakePinned();
    }
  };
  bool shares_first = false;
  for (const base::Value& value : spaces) {
    const base::DictValue* space = value.GetIfDict();
    const std::string id = space ? base::ToUpperASCII(Text(*space, "id")) : std::string();
    const auto folder = folder_of.find(id);
    if (folder == folder_of.end() || folder->second != profile_dir) {
      continue;
    }
    shares_first = shares_first || !Flag(*space, "ownSignIns");
    SidebarSpacePlan entry = NewSpace(key_profile, id, Text(*space, "name"));
    SetIcon(entry, Text(*space, "icon"));
    entry.theme = YabTheme(space->FindDict("paint"));
    take(id, &entry);
    plan.spaces.push_back(std::move(entry));
  }
  // The tiles every space shows sign in where the first space does.
  if (shares_first) {
    take(kYabSharedTiles, nullptr);
  }
  return plan;
}

SidebarPlan ParseArdiaSpaces(const base::DictValue& session, std::string_view profile_dir, std::string_view key_profile) {
  const base::DictValue* profiles = session.FindDict("profiles");
  if (!profiles) {
    return Failed(kSidebarUnsupported);
  }
  std::vector<std::string> order;
  if (const base::ListValue* list = session.FindList("profileOrder")) {
    for (const base::Value& id : *list) {
      if (id.is_string() && profiles->FindDict(id.GetString()) && !std::ranges::contains(order, id.GetString())) {
        order.push_back(id.GetString());
      }
    }
  }
  for (const auto [id, value] : *profiles) {
    if (value.is_dict() && !std::ranges::contains(order, id)) {
      order.push_back(id);
    }
  }
  const std::map<std::string, const base::DictValue*> tabs = ById(session.FindList("tabs"));
  const std::map<std::string, const base::DictValue*> windows = ById(session.FindList("windows"));
  const std::map<std::string, const base::DictValue*> groups = ById(session.FindList("groups"));
  // The window in front has the order the user last saw.
  std::vector<std::string> window_ids;
  const auto add_window = [&](const std::string& id) {
    if (windows.contains(id) && !std::ranges::contains(window_ids, id)) {
      window_ids.push_back(id);
    }
  };
  add_window(Text(session, "focusedWindowId"));
  if (const base::ListValue* list = session.FindList("windowOrder")) {
    for (const base::Value& id : *list) {
      add_window(IdOf(&id));
    }
  }
  for (const auto& [id, window] : windows) {
    add_window(id);
  }
  // A group lists its subfolders' tabs too, so a tab's folder is the deepest pinned one that has it.
  std::map<std::string, Chain> folder_of;
  for (const auto& [id, group] : groups) {
    const base::ListValue* members = Flag(*group, "pinned") ? group->FindList("tabIds") : nullptr;
    if (!members) {
      continue;
    }
    const Chain chain = FolderChain(id, groups, "parentId", "name");
    for (const base::Value& tab : *members) {
      Chain& best = folder_of[IdOf(&tab)];
      if (chain.size() > best.size()) {
        best = chain;
      }
    }
  }
  const base::DictValue* parked = session.FindDict("parkedPins");

  SidebarPlan plan;
  TheProfile(plan);
  for (const std::string& pid : order) {
    const base::DictValue& profile = *profiles->FindDict(pid);
    std::string data_id = Text(profile, "dataId");
    if (data_id.empty()) {
      data_id = pid;
    }
    if ((data_id == "default" ? std::string("Default") : "Profile " + data_id) != profile_dir ||
        plan.spaces.size() >= kMaxFileSpaces) {
      continue;
    }
    SidebarSpacePlan space = NewSpace(key_profile, pid, Text(profile, "name"));
    const std::string icon = Text(profile, "icon");
    SetIcon(space, icon.starts_with("symbol:") ? std::string_view(icon).substr(7) : std::string_view(icon));
    space.theme = ArdiaTheme(profile);
    SpaceRows rows(plan, std::string(key_profile), pid);
    std::set<std::string> seen;
    bool any_pin = false;
    const auto take = [&](const base::DictValue& tab, const Chain& chain) {
      const base::DictValue* pin = tab.FindDict("pin");
      const bool tile = pin && Text(*pin, "as") == "tile";
      const bool pinned = pin || !chain.empty();
      std::string id = Text(tab, "pinKey");
      if (id.empty()) {
        id = IdOf(tab.Find("id"));
      }
      // Pins are in every window.
      if (!id.empty() && !seen.insert(id).second) {
        return;
      }
      std::vector<Page> pages;
      if (pinned) {
        pages.push_back({Text(tab, "pinnedUrl"), Text(tab, "title")});
      }
      pages.push_back({Text(tab, "url"), Text(tab, "title")});
      std::optional<ImportNode> node = rows.Tab(id, Text(tab, "customTitle"), pages);
      if (!node) {
        return;
      }
      any_pin = any_pin || pinned;
      if (tile) {
        AddFavorite(plan, std::move(*node));
      } else if (pinned) {
        rows.AddPinned(std::move(*node), chain);
      } else {
        space.today.push_back(std::move(*node));
      }
    };
    for (const std::string& wid : window_ids) {
      const base::ListValue* ids = windows.at(wid)->FindList("tabIds");
      for (size_t i = 0; ids && i < ids->size(); ++i) {
        const std::string id = IdOf(&(*ids)[i]);
        const auto tab = tabs.find(id);
        if (tab != tabs.end() && Text(*tab->second, "profileId") == pid) {
          const auto folder = folder_of.find(id);
          take(*tab->second, folder == folder_of.end() ? Chain() : folder->second);
        }
      }
    }
    // One with no window open keeps its pins aside.
    const base::DictValue* aside = !any_pin && parked ? parked->FindDict(pid) : nullptr;
    if (const base::ListValue* list = aside ? aside->FindList("tabs") : nullptr) {
      const std::map<std::string, const base::DictValue*> folders = ById(aside->FindList("groups"));
      for (const base::Value& tab : *list) {
        if (tab.is_dict()) {
          take(tab.GetDict(), FolderChain(IdOf(tab.GetDict().Find("groupId")), folders, "parentId", "name"));
        }
      }
    }
    space.pinned = rows.TakePinned();
    plan.spaces.push_back(std::move(space));
  }
  return plan;
}

SidebarPlan ParseCrestSpaces(const base::DictValue& core, std::string_view profile_dir, std::string_view key_profile) {
  const base::ListValue* spaces = core.FindList("spaces");
  if (!spaces) {
    return Failed(kSidebarUnsupported);
  }
  SidebarPlan plan;
  TheProfile(plan);
  for (const base::Value& value : *spaces) {
    const base::DictValue* space = value.GetIfDict();
    const base::DictValue* profile = space ? space->FindDict("profile") : nullptr;
    const std::string folder = profile ? "Crest-" + IdOf(profile->Find("id")) : std::string();
    if (folder.empty() || !base::EqualsCaseInsensitiveASCII(folder, profile_dir) ||
        plan.spaces.size() >= kMaxFileSpaces) {
      continue;
    }
    std::string id = IdOf(space->Find("id"));
    if (id.empty()) {
      id = folder;
    }
    SidebarSpacePlan entry = NewSpace(key_profile, id, Text(*space, "name"));
    const std::string icon = Text(*space, "symbol");
    constexpr std::string_view kEmoji = "crest.emoji:";
    SetIcon(entry, icon.starts_with(kEmoji) ? std::string_view(icon).substr(kEmoji.size()) : std::string_view(icon));
    entry.theme = CrestTheme(*space);
    const std::map<std::string, const base::DictValue*> folders = ById(space->FindList("folders"));
    SpaceRows rows(plan, std::string(key_profile), id);
    if (const base::ListValue* tabs = space->FindList("tabs")) {
      for (const base::Value& item : *tabs) {
        const base::DictValue* tab = item.GetIfDict();
        if (!tab) {
          continue;
        }
        const std::string placement = Text(*tab, "placement");
        const bool tile = placement == "pinned";
        const bool saved = placement == "saved";
        const std::string title = Text(*tab, "title");
        std::vector<Page> pages;
        if (tile || saved) {
          pages.push_back({Text(*tab, "savedURL"), title});
        }
        pages.push_back({Text(*tab, "url"), title});
        std::optional<ImportNode> node = rows.Tab(IdOf(tab->Find("id")), Text(*tab, "customTitle"), pages);
        if (!node) {
          continue;
        }
        if (tile) {
          AddFavorite(plan, std::move(*node));
        } else if (saved) {
          rows.AddPinned(std::move(*node), FolderChain(IdOf(tab->Find("folderID")), folders, "parentID", "title"));
        } else {
          entry.today.push_back(std::move(*node));
        }
      }
    }
    entry.pinned = rows.TakePinned();
    if (const base::ListValue* archived = space->FindList("archivedTabs")) {
      for (const base::Value& item : *archived) {
        const base::DictValue* row = item.GetIfDict();
        const base::DictValue* tab = row ? row->FindDict("tab") : nullptr;
        if (!tab) {
          continue;
        }
        // Seconds since 2001-01-01. Compared as doubles first: a hostile number has no int64_t.
        const double at = (row->FindDouble("archivedAt").value_or(0) + 978'307'200) * 1000;
        if (!(at > 0 && at < 1e15)) {
          continue;
        }
        const std::string title = Text(*tab, "title");
        std::optional<ImportNode> node = rows.Tab("archived:" + IdOf(tab->Find("id")), Text(*tab, "customTitle"),
                                                  {{Text(*tab, "url"), title}, {Text(*tab, "savedURL"), title}});
        if (node) {
          plan.archive.push_back({.key = node->key,
                                  .space_key = entry.key,
                                  .url = node->url,
                                  .title = node->title_override.value_or(node->title),
                                  .archived_at = static_cast<int64_t>(at),
                                  .automatic = Text(*row, "reason") == "autoCleanup"});
        }
      }
    }
    plan.spaces.push_back(std::move(entry));
  }
  return plan;
}

}  // namespace clu
