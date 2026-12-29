// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/importer/clu_session_file.h"

#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <utility>

#include "base/containers/span_reader.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_util.h"
#include "base/numerics/byte_conversions.h"
#include "base/pickle.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_view_util.h"
#include "base/strings/utf_string_conversions.h"
#include "clu/browser/importer/clu_import_rules.h"

namespace clu {

namespace {

// Command ids of components/sessions/core/session_service_commands.cc. They are written to disk, so they never change.
constexpr uint8_t kSetTabWindow = 0;
constexpr uint8_t kSetTabIndexInWindow = 2;
constexpr uint8_t kUpdateTabNavigation = 6;
constexpr uint8_t kSetSelectedNavigationIndex = 7;
constexpr uint8_t kTabClosed = 16;
constexpr uint8_t kWindowClosed = 17;
// 1 is plain, 3 plain with a marker after the initial state; 2 and 4 are encrypted.
constexpr int32_t kPlainVersions[] = {1, 3};

struct SessionTab {
  int32_t window = 0;
  int32_t index = 0;
  int32_t selected = -1;
  // Navigation index to {url, title}.
  std::map<int32_t, std::pair<std::string, std::string>> pages;
};

std::optional<std::pair<int32_t, int32_t>> TwoInts(base::span<const uint8_t> body) {
  if (body.size() < 8) {
    return std::nullopt;
  }
  return std::pair(base::I32FromLittleEndian(body.first<4>()), base::I32FromLittleEndian(body.subspan<4, 4>()));
}

}  // namespace

OpenTabsResult::OpenTabsResult() = default;
OpenTabsResult::OpenTabsResult(OpenTabsResult&&) = default;
OpenTabsResult& OpenTabsResult::operator=(OpenTabsResult&&) = default;
OpenTabsResult::~OpenTabsResult() = default;

void AddOpenTab(OpenTabsResult& result,
                std::string_view key_profile,
                std::string_view url,
                std::string_view title,
                int source_container) {
  // The browser's own pages (a new tab, its settings) are nothing to bring, so they don't count as left out.
  if (url.empty() || url.starts_with("about:") || url.starts_with("chrome")) {
    return;
  }
  const std::optional<std::string> kept = ImportUrl(url);
  if (!kept || result.tabs.size() >= kMaxImportOpenTabs) {
    ++result.skipped;
    AddSkippedItem(result.skipped_items, title, url, kept ? ImportSkipReason::kLimit : ImportSkipReason::kAddress);
    return;
  }
  ImportNode tab;
  tab.key = base::StrCat({key_profile, "/tab:", *kept});
  if (source_container) {
    tab.key = base::StrCat({key_profile, "/tab@", base::NumberToString(source_container), ":", *kept});
  }
  tab.source_container = source_container;
  if (std::ranges::any_of(result.tabs, [&](const ImportNode& t) { return t.key == tab.key; })) {
    return;
  }
  tab.url = *kept;
  tab.title = ImportTitle(title);
  if (tab.title.empty()) {
    tab.title = ImportHost(*kept);
  }
  result.tabs.push_back(std::move(tab));
}

OpenTabsResult ParseSessionFile(base::span<const uint8_t> data, std::string_view key_profile) {
  OpenTabsResult result;
  if (data.size() < 8 || base::as_string_view(data.first<4>()) != "SNSS" ||
      !std::ranges::contains(kPlainVersions, base::I32FromLittleEndian(data.subspan<4, 4>()))) {
    result.unreadable = true;
    return result;
  }
  std::map<int32_t, SessionTab> tabs;
  std::set<int32_t> closed_tabs;
  std::set<int32_t> closed_windows;
  base::SpanReader<const uint8_t> reader(data.subspan<8>());
  uint16_t size = 0;
  while (reader.ReadU16LittleEndian(size) && size > 0) {
    // The size counts the id. A last command cut short by a crash ends the file.
    const std::optional<base::span<const uint8_t>> command = reader.Read(size);
    if (!command) {
      break;
    }
    const uint8_t id = command->front();
    const base::span<const uint8_t> body = command->subspan<1>();
    if (id == kUpdateTabNavigation) {
      base::PickleIterator pickle = base::PickleIterator::WithData(body);
      int tab = 0;
      int index = 0;
      std::string url;
      std::u16string title;
      if (pickle.ReadInt(&tab) && pickle.ReadInt(&index) && pickle.ReadString(&url)) {
        std::ignore = pickle.ReadString16(&title);
        tabs[tab].pages[index] = {std::move(url), base::UTF16ToUTF8(title)};
      }
      continue;
    }
    if (id == kTabClosed || id == kWindowClosed) {
      if (body.size() >= 4) {
        (id == kTabClosed ? closed_tabs : closed_windows).insert(base::I32FromLittleEndian(body.first<4>()));
      }
      continue;
    }
    const std::optional<std::pair<int32_t, int32_t>> ints = TwoInts(body);
    if (!ints) {
      continue;
    }
    if (id == kSetTabWindow) {
      tabs[ints->second].window = ints->first;
    } else if (id == kSetTabIndexInWindow) {
      tabs[ints->first].index = ints->second;
    } else if (id == kSetSelectedNavigationIndex) {
      tabs[ints->first].selected = ints->second;
    }
  }
  std::vector<const SessionTab*> open;
  for (const auto& [id, tab] : tabs) {
    if (!closed_tabs.contains(id) && !closed_windows.contains(tab.window) && !tab.pages.empty()) {
      open.push_back(&tab);
    }
  }
  std::ranges::stable_sort(open, [](const SessionTab* a, const SessionTab* b) {
    return std::pair(a->window, a->index) < std::pair(b->window, b->index);
  });
  for (const SessionTab* tab : open) {
    const auto selected = tab->pages.find(tab->selected);
    const auto& [url, title] = selected == tab->pages.end() ? tab->pages.rbegin()->second : selected->second;
    AddOpenTab(result, key_profile, url, title);
  }
  return result;
}

std::optional<base::FilePath> LastSessionFile(const base::FilePath& profile) {
  std::optional<base::FilePath> last;
  base::FileEnumerator files(profile.Append("Sessions"), /*recursive=*/false, base::FileEnumerator::FILES,
                             "Session_*");
  for (base::FilePath file = files.Next(); !file.empty(); file = files.Next()) {
    // The name ends in the time the session began, always the same number of digits.
    if (!base::IsLink(file) && (!last || file.BaseName().value() > last->BaseName().value())) {
      last = file;
    }
  }
  if (!last) {
    const base::FilePath old = profile.Append("Current Session");
    if (base::PathExists(old) && !base::IsLink(old) && !base::DirectoryExists(old)) {
      last = old;
    }
  }
  return last;
}

OpenTabsResult ReadOpenTabs(const base::FilePath& profile, std::string_view key_profile) {
  const std::optional<base::FilePath> file = LastSessionFile(profile);
  if (!file) {
    return OpenTabsResult();
  }
  std::string data;
  if (!base::ReadFileToStringWithMaxSize(*file, &data, kMaxSessionBytes)) {
    OpenTabsResult failed;
    failed.unreadable = true;
    return failed;
  }
  return ParseSessionFile(base::as_byte_span(data), key_profile);
}

}  // namespace clu
