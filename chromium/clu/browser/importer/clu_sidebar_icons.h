// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_IMPORTER_CLU_SIDEBAR_ICONS_H_
#define CLU_BROWSER_IMPORTER_CLU_SIDEBAR_ICONS_H_

#include <deque>
#include <memory>
#include <string>
#include <vector>

#include "base/files/file_path.h"
#include "base/memory/weak_ptr.h"
#include "services/data_decoder/public/cpp/data_decoder.h"

class Profile;
class SkBitmap;

namespace clu {

// Puts the icons the source browser kept for its tabs (clu_sidebar_icon_file.h) into the profile's favicon database, so
// an imported row shows its site's icon without a fetch. One at a time after the import, which never waits for it: each
// is read off the UI thread and decoded in the sandboxed decoder. A page that has an icon keeps it, and a visit replaces
// an imported one. What a quit cuts short, the sidebar fetches as for any row without an icon (CluIconBackfill).
class CluSidebarIcons {
 public:
  // Tabs past this many in one run keep the globe until their icon is fetched.
  static constexpr size_t kMaxIcons = 5000;

  struct Item {
    // SidebarSpacePlan's "item:<id>" or SidebarArchiveItem's "archive:<id>".
    std::string key;
    std::string url;
  };

  CluSidebarIcons();
  CluSidebarIcons(const CluSidebarIcons&) = delete;
  CluSidebarIcons& operator=(const CluSidebarIcons&) = delete;
  ~CluSidebarIcons();

  // The first icon of a page is the one kept.
  void Add(base::WeakPtr<Profile> profile, const base::FilePath& root, std::vector<Item> items);

 private:
  struct Job;

  void Next();
  void OnRead(std::string bytes);
  void OnDecoded(const std::string& name, const SkBitmap& bitmap);

  // The front one is under way.
  std::deque<std::unique_ptr<Job>> jobs_;
  data_decoder::DataDecoder decoder_;
  base::WeakPtrFactory<CluSidebarIcons> weak_factory_{this};
};

}  // namespace clu

#endif  // CLU_BROWSER_IMPORTER_CLU_SIDEBAR_ICONS_H_
