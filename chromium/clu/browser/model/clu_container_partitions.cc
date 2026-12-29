// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/model/clu_container_partitions.h"

#include <optional>
#include <utility>

#include "base/barrier_closure.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/supports_user_data.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/security_principal.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "services/network/public/mojom/clear_data_filter.mojom.h"
#include "services/network/public/mojom/cookie_manager.mojom.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "url/gurl.h"

namespace clu {

namespace {

// One partition domain per container, so AsyncObliterateStoragePartition() deletes exactly one.
constexpr char kDomainPrefix[] = "rio-container-";
constexpr char kEmptyDomain[] = "rio-empty";

// The empty partitions of a context that no page uses.
class EmptyPartitions : public base::SupportsUserData::Data {
 public:
  static EmptyPartitions& Of(content::BrowserContext* context) {
    static const char kKey = 0;
    auto* data = static_cast<EmptyPartitions*>(context->GetUserData(&kKey));
    if (!data) {
      auto made = std::make_unique<EmptyPartitions>();
      data = made.get();
      context->SetUserData(&kKey, std::move(made));
    }
    return *data;
  }

  std::vector<content::StoragePartitionConfig> free;
  int made = 0;
};

// The code cache and the HTTP cache are two steps, `mask` a third; `done` runs after the last.
void ClearPartition(content::StoragePartition* partition,
                    uint32_t mask,
                    bool caches,
                    base::Time begin,
                    base::Time end,
                    base::OnceClosure done) {
  const base::RepeatingClosure step = base::BarrierClosure(
      (mask ? 1 : 0) + (caches ? 2 : 0), std::move(done));
  if (mask) {
    partition->ClearData(
        mask,
        /*filter_builder=*/nullptr,
        content::StoragePartition::StorageKeyPolicyMatcherFunction(),
        network::mojom::CookieDeletionFilter::New(),
        /*perform_storage_cleanup=*/true, begin, end, step);
  }
  if (!caches) {
    return;
  }
  partition->ClearCodeCaches(begin, end, base::NullCallback(), step);
  partition->GetNetworkContext()->ClearHttpCache(
      begin, end, /*filter=*/nullptr,
      mojo::WrapCallbackWithDefaultInvokeIfNotRun(base::OnceClosure(step)));
}

}  // namespace

content::StoragePartitionConfig ContainerPartitionConfig(
    content::BrowserContext* context,
    std::string_view container_id) {
  if (container_id.empty() || context->IsOffTheRecord()) {
    return content::StoragePartitionConfig::CreateDefault(context);
  }
  return content::StoragePartitionConfig::Create(
      context, base::StrCat({kDomainPrefix, container_id}),
      /*partition_name=*/std::string(), /*in_memory=*/false);
}

std::string ContainerOfPage(content::WebContents* contents) {
  if (!contents) {
    return std::string();
  }
  const std::string& domain = contents->GetSiteInstance()
                                  ->GetSecurityPrincipal()
                                  .GetStoragePartitionConfig()
                                  .partition_domain();
  const std::optional<std::string_view> id =
      base::RemovePrefix(domain, kDomainPrefix);
  return id ? std::string(*id) : std::string();
}

std::unique_ptr<content::WebContents> CreatePageInContainer(
    content::BrowserContext* context,
    std::string_view container_id,
    bool initially_hidden) {
  if (!container_id.empty() && !context->IsOffTheRecord()) {
    return CreatePageInPartition(
        context, ContainerPartitionConfig(context, container_id),
        initially_hidden);
  }
  content::WebContents::CreateParams params(context);
  params.initially_hidden = initially_hidden;
  return content::WebContents::Create(params);
}

content::StoragePartitionConfig TakeEmptyPartition(
    content::BrowserContext* context) {
  EmptyPartitions& all = EmptyPartitions::Of(context);
  if (!all.free.empty()) {
    content::StoragePartitionConfig partition = std::move(all.free.back());
    all.free.pop_back();
    return partition;
  }
  return content::StoragePartitionConfig::Create(
      context, kEmptyDomain, base::NumberToString(++all.made),
      /*in_memory=*/true);
}

void ReturnEmptyPartition(content::BrowserContext* context,
                          const content::StoragePartitionConfig& partition) {
  content::StoragePartition* loaded =
      context->GetStoragePartition(partition, /*can_create=*/false);
  base::OnceClosure free = base::BindOnce(
      [](base::WeakPtr<content::BrowserContext> context,
         content::StoragePartitionConfig partition) {
        if (context) {
          EmptyPartitions::Of(context.get()).free.push_back(partition);
        }
      },
      context->GetWeakPtr(), partition);
  if (!loaded) {
    std::move(free).Run();
    return;
  }
  ClearPartition(loaded, ~0u, /*caches=*/true, base::Time(), base::Time::Max(),
                 std::move(free));
}

std::unique_ptr<content::WebContents> CreatePageInPartition(
    content::BrowserContext* context,
    const content::StoragePartitionConfig& partition,
    bool initially_hidden) {
  content::WebContents::CreateParams params(
      context, content::SiteInstance::CreateForFixedStoragePartition(
                   context, GURL(), partition));
  params.initially_hidden = initially_hidden;
  return content::WebContents::Create(params);
}

void ClearContainerData(content::BrowserContext* context,
                        std::string_view container_id,
                        base::Time begin,
                        base::Time end,
                        ContainerDataTypes types,
                        base::OnceClosure done) {
  constexpr uint32_t kCookies =
      content::StoragePartition::REMOVE_DATA_MASK_COOKIES |
      content::StoragePartition::REMOVE_DATA_MASK_DEVICE_BOUND_SESSIONS;
  const uint32_t mask =
      (types.cookies ? kCookies : 0u) |
      (types.site_data
           ? ~(kCookies |
               content::StoragePartition::REMOVE_DATA_MASK_SHADER_CACHE)
           : 0u);
  if (container_id.empty() || (!mask && !types.caches)) {
    std::move(done).Run();
    return;
  }
  ClearPartition(context->GetStoragePartition(
                     ContainerPartitionConfig(context, container_id)),
                 mask, types.caches, begin, end, std::move(done));
}

void EraseContainer(content::BrowserContext* context,
                    std::string_view container_id,
                    base::OnceCallback<void(bool)> done) {
  const content::StoragePartitionConfig config =
      ContainerPartitionConfig(context, container_id);
  if (config.is_default()) {
    std::move(done).Run(true);
    return;
  }
  const bool loaded =
      context->GetStoragePartition(config, /*can_create=*/false) != nullptr;
  base::OnceClosure erase = base::BindOnce(
      [](base::WeakPtr<content::BrowserContext> context, std::string domain,
         bool loaded, base::OnceCallback<void(bool)> done) {
        if (!context) {
          std::move(done).Run(false);
          return;
        }
        context->AsyncObliterateStoragePartition(
            domain, base::DoNothing(),
            base::BindOnce(std::move(done), !loaded));
      },
      context->GetWeakPtr(), config.partition_domain(), loaded,
      std::move(done));
  if (loaded) {
    // Obliterating a loaded partition leaves its caches.
    ClearContainerData(context, container_id, base::Time(), base::Time::Max(),
                       ContainerDataTypes(), std::move(erase));
  } else {
    std::move(erase).Run();
  }
}

}  // namespace clu
