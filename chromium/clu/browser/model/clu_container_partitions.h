// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_MODEL_CLU_CONTAINER_PARTITIONS_H_
#define CLU_BROWSER_MODEL_CLU_CONTAINER_PARTITIONS_H_

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "base/functional/callback_forward.h"
#include "base/time/time.h"
#include "content/public/browser/storage_partition_config.h"

namespace content {
class BrowserContext;
class WebContents;
}  // namespace content

// A container is a content StoragePartition of its own, on disk under <profile>/Storage/ext/rio-container-<id>: its own
// cookie jar, cache, localStorage, IndexedDB, service workers and network context. A page gets it from the SiteInstance
// it is made with (SiteInstance::CreateForFixedStoragePartition()), and content keeps it through every navigation,
// frame, worker and window.open() of that page, so a page can only change container by being made again.
namespace clu {

// The partition of `container_id`; the profile's own for an empty id.
content::StoragePartitionConfig ContainerPartitionConfig(
    content::BrowserContext* context,
    std::string_view container_id);

// The container `contents` was made in, or empty.
std::string ContainerOfPage(content::WebContents* contents);

// A new page in `container_id` (the profile's own data for an empty id). Every page Rio makes for a row comes from
// here.
std::unique_ptr<content::WebContents> CreatePageInContainer(
    content::BrowserContext* context,
    std::string_view container_id,
    bool initially_hidden = false);

// ---- empty partitions ------------------------------------------------------------------------------------------------
// A partition in memory with nothing in it: no cookie, no cache, nobody signed in. For a page an agent tests a site
// with; never for a tab. Give it back once its last page is gone, and it is emptied for the next one: content keeps a
// partition until its context goes, so one per page would add up.
content::StoragePartitionConfig TakeEmptyPartition(
    content::BrowserContext* context);
void ReturnEmptyPartition(content::BrowserContext* context,
                          const content::StoragePartitionConfig& partition);
std::unique_ptr<content::WebContents> CreatePageInPartition(
    content::BrowserContext* context,
    const content::StoragePartitionConfig& partition,
    bool initially_hidden);

// What ClearContainerData() deletes.
struct ContainerDataTypes {
  bool cookies = true;
  bool site_data = true;
  bool caches = true;
};

// Deletes the container's data of these types made in [begin, end). Its open pages keep running.
void ClearContainerData(content::BrowserContext* context,
                        std::string_view container_id,
                        base::Time begin,
                        base::Time end,
                        ContainerDataTypes types,
                        base::OnceClosure done);

// Deletes the container's storage for good. `done(true)` when all of it went, `done(false)` when its partition was
// loaded this run: then the data is cleared now and the files go at a launch that has not loaded it.
void EraseContainer(content::BrowserContext* context,
                    std::string_view container_id,
                    base::OnceCallback<void(bool)> done);

}  // namespace clu

#endif  // CLU_BROWSER_MODEL_CLU_CONTAINER_PARTITIONS_H_
