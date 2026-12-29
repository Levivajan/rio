// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_SITE_CLU_FILTER_LISTS_H_
#define CLU_BROWSER_SITE_CLU_FILTER_LISTS_H_

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/callback_list.h"
#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "clu/browser/settings/clu_app_settings.h"
#include "clu/browser/site/clu_filter_compiler.h"

namespace base {
template <typename T>
class NoDestructor;
}  // namespace base

namespace network {
class SimpleURLLoader;
}  // namespace network

namespace clu {

// The filter lists the user added in Settings (blocking.lists), for every profile's blocker. Each list's text is a file
// under "Filter Lists" in the user data folder, read from its address when it is added and again once it is four days
// old. Reading and compiling (clu_filter_compiler.h) happen off the UI thread. A list that cannot be read keeps its
// last copy. The requests carry no cookies and name no profile.
class CluFilterLists : public CluAppSettings::Observer {
 public:
  struct Status {
    std::string url;
    bool loading = false;
    // The last try failed: the address gave nothing, or nothing Rio can use.
    bool failed = false;
    // The lines in use; 0 for a list that is off.
    int filters = 0;
    // When the copy in use was read; null for none.
    base::Time updated;
  };

  // Made with the first blocker and never gone.
  static CluFilterLists* Get();

  CluFilterLists(const CluFilterLists&) = delete;
  CluFilterLists& operator=(const CluFilterLists&) = delete;

  // Whether the lists on this Mac are compiled. Blockers wait for it, so the first page has them.
  bool loaded() const { return loaded_; }
  const CompiledFilters& compiled() const { return compiled_; }
  // What `compiled()` came from, for the blocker's installed version: empty without a list.
  const std::string& version() const { return version_; }

  // Runs `callback` when `compiled()` changed.
  base::CallbackListSubscription AddCallback(base::RepeatingClosure callback);

  std::vector<Status> List() const;
  // Reads every list that is on again now.
  void Refresh();

  // CluAppSettings::Observer:
  void OnAppSettingsChanged() override;

 private:
  friend class base::NoDestructor<CluFilterLists>;
  struct Loaded;
  struct Source {
    std::unique_ptr<network::SimpleURLLoader> loader;
    bool failed = false;
    int filters = 0;
    base::Time updated;
  };

  CluFilterLists();
  ~CluFilterLists() override;

  static Loaded LoadFrom(const base::FilePath& dir,
                         std::vector<FilterListEntry> entries);
  void Load();
  void OnLoaded(int generation, Loaded loaded);
  // Fetches each list that is on and has no copy, or one too old (`all`: every list that is on).
  void Fetch(bool all);
  void OnFetched(std::string url, base::FilePath fetched);
  void OnSaved(std::string url, bool saved);

  base::FilePath dir_;
  std::vector<FilterListEntry> entries_;
  std::map<std::string, Source> sources_;
  // Counts Load() calls: an answer for older entries is dropped.
  int generation_ = 0;
  bool loaded_ = false;
  CompiledFilters compiled_;
  std::string version_;
  base::RepeatingClosureList callbacks_;
  base::RepeatingTimer timer_;
  base::WeakPtrFactory<CluFilterLists> weak_ptr_factory_{this};
};

}  // namespace clu

#endif  // CLU_BROWSER_SITE_CLU_FILTER_LISTS_H_
