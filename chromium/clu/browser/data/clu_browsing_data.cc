// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/data/clu_browsing_data.h"

#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/barrier_closure.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/scoped_observation.h"
#include "base/supports_user_data.h"
#include "base/time/time.h"
#include "chrome/browser/profiles/profile.h"
#include "clu/browser/importer/clu_site_storage.h"
#include "clu/browser/model/clu_container_partitions.h"
#include "clu/browser/model/clu_containers.h"
#include "clu/browser/model/clu_model_service.h"
#include "content/public/browser/browsing_data_filter_builder.h"
#include "content/public/browser/browsing_data_remover.h"
#include "content/public/browser/browsing_data_remover_delegate.h"
#include "net/base/registry_controlled_domains/registry_controlled_domain.h"
#include "url/gurl.h"

namespace clu {

namespace {

// Deletes itself once the remover reports back.
class RemoverJob : public content::BrowsingDataRemover::Observer {
 public:
  RemoverJob(content::BrowsingDataRemover* remover, base::OnceClosure done)
      : remover_(remover), done_(std::move(done)) {}
  RemoverJob(const RemoverJob&) = delete;
  RemoverJob& operator=(const RemoverJob&) = delete;
  ~RemoverJob() override = default;

  void Start(const ClearPlan& plan) {
    // The remover reports only to observers registered before the task starts.
    observation_.Observe(remover_);
    remover_->RemoveAndReply(plan.begin, plan.end, plan.remove_mask,
                             plan.origin_mask, this);
  }

  void StartFiltered(
      uint64_t remove_mask,
      std::unique_ptr<content::BrowsingDataFilterBuilder> filter) {
    observation_.Observe(remover_);
    remover_->RemoveWithFilterAndReply(
        base::Time(), base::Time::Max(), remove_mask,
        content::BrowsingDataRemover::ORIGIN_TYPE_UNPROTECTED_WEB,
        std::move(filter), this);
  }

  // content::BrowsingDataRemover::Observer:
  void OnBrowsingDataRemoverDone(uint64_t failed_data_types) override {
    if (failed_data_types) {
      LOG(WARNING) << "clu: clear browsing data failed for types "
                   << failed_data_types;
    }
    observation_.Reset();
    std::move(done_).Run();
    delete this;
  }

 private:
  const raw_ptr<content::BrowsingDataRemover> remover_;
  base::OnceClosure done_;
  base::ScopedObservation<content::BrowsingDataRemover,
                          content::BrowsingDataRemover::Observer>
      observation_{this};
};

constexpr char kStagedSiteStorageClearerKey[] = "CluStagedSiteStorageClearer";

// The profile's remover delegate, with staged site storage dropped on a clear of cookies or site storage of every
// site. Owned by the profile. ChromeBrowsingDataRemoverDelegate::Shutdown() sets the remover's delegate to null before
// `inner_` goes, so the remover never calls this after that.
class StagedSiteStorageClearer : public content::BrowsingDataRemoverDelegate,
                                 public base::SupportsUserData::Data {
 public:
  StagedSiteStorageClearer(Profile* profile,
                           content::BrowsingDataRemoverDelegate* inner)
      : profile_(profile), profile_dir_(profile->GetPath()), inner_(inner) {}

  // content::BrowsingDataRemoverDelegate:
  EmbedderOriginTypeMatcher GetOriginTypeMatcher() override {
    return inner_ ? inner_->GetOriginTypeMatcher() : EmbedderOriginTypeMatcher();
  }
  bool MayRemoveDownloadHistory() override {
    return !inner_ || inner_->MayRemoveDownloadHistory();
  }
  void RemoveEmbedderData(const base::Time& delete_begin,
                          const base::Time& delete_end,
                          uint64_t remove_mask,
                          content::BrowsingDataFilterBuilder* filter_builder,
                          uint64_t origin_type_mask,
                          base::OnceCallback<void(uint64_t)> callback) override {
    // A clear of one site (View ▸ Clear Cookies and Refresh, a Clear-Site-Data header) keeps the staged batches.
    const bool staged =
        (remove_mask & (content::BrowsingDataRemover::DATA_TYPE_COOKIES |
                        content::BrowsingDataRemover::DATA_TYPE_DOM_STORAGE)) &&
        (!filter_builder || filter_builder->MatchesAllOriginsAndDomains());
    if (staged) {
      // On the import's file sequence, so it never runs while a batch is being staged; the removal reports done after.
      callback = base::BindOnce(
          [](const base::FilePath& profile_dir, base::Time since,
             base::OnceCallback<void(uint64_t)> done, uint64_t failed) {
            ImportFileRunner()->PostTaskAndReply(
                FROM_HERE,
                base::BindOnce(&DeletePendingSiteStorage, profile_dir, since),
                base::BindOnce(std::move(done), failed));
          },
          profile_dir_, delete_begin, std::move(callback));
    }
    callback = ClearContainersToo(delete_begin, delete_end, remove_mask,
                                  filter_builder, origin_type_mask,
                                  std::move(callback));
    if (inner_) {
      inner_->RemoveEmbedderData(delete_begin, delete_end, remove_mask,
                                 filter_builder, origin_type_mask,
                                 std::move(callback));
    } else {
      std::move(callback).Run(0);
    }
  }
  void OnStartRemoving() override {
    if (inner_) {
      inner_->OnStartRemoving();
    }
  }
  void OnDoneRemoving() override {
    if (inner_) {
      inner_->OnDoneRemoving();
    }
  }

 private:
  // A removal over every site means the containers' sites too; Chromium's remover knows the profile's own partition
  // only. The answer waits for them.
  base::OnceCallback<void(uint64_t)> ClearContainersToo(
      const base::Time& begin,
      const base::Time& end,
      uint64_t remove_mask,
      content::BrowsingDataFilterBuilder* filter_builder,
      uint64_t origin_type_mask,
      base::OnceCallback<void(uint64_t)> callback) {
    using Remover = content::BrowsingDataRemover;
    ContainerDataTypes types;
    types.cookies = remove_mask & Remover::DATA_TYPE_COOKIES;
    types.site_data = remove_mask & Remover::DATA_TYPE_DOM_STORAGE;
    types.caches = remove_mask & Remover::DATA_TYPE_CACHE;
    const bool every_site =
        (origin_type_mask & Remover::ORIGIN_TYPE_UNPROTECTED_WEB) &&
        (!filter_builder ||
         (filter_builder->MatchesAllOriginsAndDomains() &&
          !filter_builder->GetStoragePartitionConfig().has_value()));
    CluModelService* model =
        every_site && (types.cookies || types.site_data || types.caches)
            ? CluModelService::Get(profile_)
            : nullptr;
    if (!model) {
      return callback;
    }
    std::vector<std::string> ids = model->containers().removed();
    for (const Container& container : model->containers().list()) {
      ids.push_back(container.id);
    }
    // One step for the wrapped delegate, one for each container.
    auto answer = base::MakeRefCounted<base::RefCountedData<uint64_t>>(0u);
    const base::RepeatingClosure step = base::BarrierClosure(
        static_cast<int>(ids.size()) + 1,
        base::BindOnce(
            [](scoped_refptr<base::RefCountedData<uint64_t>> answer,
               base::OnceCallback<void(uint64_t)> callback) {
              std::move(callback).Run(answer->data);
            },
            answer, std::move(callback)));
    for (const std::string& id : ids) {
      ClearContainerData(profile_, id, begin, end, types, step);
    }
    return base::BindOnce(
        [](scoped_refptr<base::RefCountedData<uint64_t>> answer,
           base::RepeatingClosure step, uint64_t failed) {
          answer->data = failed;
          step.Run();
        },
        answer, step);
  }

  const raw_ptr<Profile, DanglingUntriaged> profile_;
  const base::FilePath profile_dir_;
  raw_ptr<content::BrowsingDataRemoverDelegate, DanglingUntriaged> inner_;
};

}  // namespace

void ClearStagedSiteStorageWithBrowsingData(Profile* profile) {
  if (!profile || profile->IsOffTheRecord() ||
      profile->GetUserData(kStagedSiteStorageClearerKey)) {
    return;
  }
  // The remover, made on first use, already holds the profile's own delegate; this one wraps it.
  content::BrowsingDataRemover* remover = profile->GetBrowsingDataRemover();
  auto clearer = std::make_unique<StagedSiteStorageClearer>(
      profile, profile->GetBrowsingDataRemoverDelegate());
  remover->SetEmbedderDelegate(clearer.get());
  profile->SetUserData(kStagedSiteStorageClearerKey, std::move(clearer));
}

void ClearSiteData(Profile* profile,
                   const GURL& url,
                   uint64_t remove_mask,
                   std::string_view container_id,
                   base::OnceClosure done) {
  std::string site = net::registry_controlled_domains::GetDomainAndRegistry(
      url, net::registry_controlled_domains::INCLUDE_PRIVATE_REGISTRIES);
  if (site.empty()) {
    site = url.host();
  }
  if (!profile || site.empty() || !remove_mask) {
    std::move(done).Run();
    return;
  }
  std::unique_ptr<content::BrowsingDataFilterBuilder> filter =
      content::BrowsingDataFilterBuilder::Create(
          content::BrowsingDataFilterBuilder::Mode::kDelete);
  filter->AddRegisterableDomain(site);
  if (!container_id.empty()) {
    filter->SetStoragePartitionConfig(
        ContainerPartitionConfig(profile, container_id));
  }
  (new RemoverJob(profile->GetBrowsingDataRemover(), std::move(done)))
      ->StartFiltered(remove_mask, std::move(filter));
}

void RunClearPlan(Profile* profile,
                  const ClearPlan& plan,
                  base::OnceClosure done) {
  CluModelService* model = plan.archive ? CluModelService::Get(profile) : nullptr;
  // Site storage an import staged for the next launch goes with the cookies and site data it would bring back, in
  // the remover's own removal (ClearStagedSiteStorageWithBrowsingData()).
  ClearStagedSiteStorageWithBrowsingData(profile);
  const int parts = (plan.remove_mask ? 1 : 0) + (model ? 1 : 0);
  if (parts == 0) {
    std::move(done).Run();
    return;
  }
  base::RepeatingClosure barrier = base::BarrierClosure(parts, std::move(done));
  if (plan.remove_mask) {
    (new RemoverJob(profile->GetBrowsingDataRemover(), barrier))->Start(plan);
  }
  if (model) {
    model->ClearArchiveBetween(
        plan.archive_begin_ms, plan.archive_end_ms,
        base::BindOnce([](base::OnceClosure done, int) { std::move(done).Run(); },
                       barrier));
  }
}

}  // namespace clu
