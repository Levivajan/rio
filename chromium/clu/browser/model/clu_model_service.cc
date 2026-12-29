// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/model/clu_model_service.h"

#include <algorithm>
#include <iterator>
#include <map>
#include <tuple>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_writer.h"
#include "base/logging.h"
#include "base/no_destructor.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/thread_pool.h"
#include "base/time/clock.h"
#include "base/time/default_clock.h"
#include "base/time/default_tick_clock.h"
#include "clu/browser/model/clu_page_state.h"
#include "clu/browser/model/clu_tab_rules.h"
#include "clu/browser/ui/webui/bridge/validation.h"
#include "content/public/browser/web_contents.h"

namespace clu {

namespace {

std::string TabCount(size_t n) {
  return n == 1 ? std::string("1 tab")
                : base::StrCat({base::NumberToString(n), " tabs"});
}

const base::TickClock* TickClockOrDefault(const base::TickClock* clock) {
  return clock ? clock : base::DefaultTickClock::GetInstance();
}

}  // namespace

CluModelService::PendingClear::PendingClear() = default;
CluModelService::PendingClear::PendingClear(const PendingClear&) = default;
CluModelService::PendingClear& CluModelService::PendingClear::operator=(
    const PendingClear&) = default;
CluModelService::PendingClear::~PendingClear() = default;

CluModelService::MovedRows::MovedRows() = default;
CluModelService::MovedRows::MovedRows(MovedRows&&) = default;
CluModelService::MovedRows& CluModelService::MovedRows::operator=(
    MovedRows&&) = default;
CluModelService::MovedRows::~MovedRows() = default;

CluModelService::CluModelService(base::FilePath store_path,
                                 const base::Clock* clock,
                                 const base::TickClock* tick_clock)
    : clock_(clock ? clock : base::DefaultClock::GetInstance()),
      store_(base::ThreadPool::CreateSequencedTaskRunner(
                 {base::MayBlock(), base::TaskPriority::USER_VISIBLE,
                  base::TaskShutdownBehavior::BLOCK_SHUTDOWN}),
             std::move(store_path)),
      clear_timer_(TickClockOrDefault(tick_clock)),
      write_timer_(TickClockOrDefault(tick_clock)),
      sweep_timer_(TickClockOrDefault(tick_clock)),
      archive_notice_timer_(TickClockOrDefault(tick_clock)) {
  store_.AsyncCall(&CluStore::Load)
      .WithArgs(NowMs())
      .Then(base::BindOnce(&CluModelService::OnLoaded,
                           weak_ptr_factory_.GetWeakPtr()));
}

CluModelService::~CluModelService() = default;

void CluModelService::Shutdown() {
  if (shut_down_) {
    return;
  }
  // The toast never ends now: the pending Clear archives, then everything still unwritten goes out. The store's
  // sequence blocks shutdown, so the writes land.
  CommitClear();
  sweep_timer_.Stop();
  archive_notice_timer_.Stop();
  clear_timer_.Stop();
  write_timer_.Stop();
  if (write_failures_ > 0) {
    // The last chance: whatever the file is by now, it gets everything.
    tree_.TouchAll();
  }
  Write();
  store_.AsyncCall(&CluStore::BackUpAtQuit).Then(base::BindOnce([](bool) {}));
  shut_down_ = true;
  for (Observer& observer : observers_) {
    observer.OnModelShuttingDown(this);
  }
}

std::string CluModelService::TakeLaunchRow(const std::string& space_id) {
  if (!loaded_ || !launch_rows_taken_.insert(space_id).second) {
    return std::string();
  }
  const std::string& id = tree_.SpaceState(space_id).active_tab_id;
  const TabNode* node = tree_.Get(id);
  return node && node->is_tab() ? id : std::string();
}

void CluModelService::WhenLoaded(base::OnceClosure callback) {
  if (loaded_) {
    std::move(callback).Run();
    return;
  }
  on_loaded_.push_back(std::move(callback));
}

const SpaceRow* CluModelService::FindSpace(std::string_view space_id) const {
  for (const SpaceRow& space : spaces_) {
    if (space.id == space_id) {
      return &space;
    }
  }
  return nullptr;
}

bool CluModelService::HasSpaceRows(std::string_view space_id) const {
  return std::ranges::any_of(tree_.All(), [&](const TabNode* node) {
    return node->section != Section::kFavorite && node->space_id == space_id;
  });
}

std::set<std::string> CluModelService::SpacesWithRows() const {
  std::set<std::string> ids;
  for (const TabNode* node : tree_.All()) {
    if (node->section != Section::kFavorite) {
      ids.insert(node->space_id);
    }
  }
  return ids;
}

const std::string& CluModelService::default_space_id() const {
  static const base::NoDestructor<std::string> none;
  return spaces_.empty() ? *none : spaces_.front().id;
}

void CluModelService::SetProfileId(std::string profile_id) {
  if (profile_id_ == profile_id) {
    return;
  }
  profile_id_ = std::move(profile_id);
  NotifyChanged();
}

void CluModelService::SetSpaces(std::vector<SpaceRow> spaces,
                                const std::set<std::string>& elsewhere) {
  spaces_ = std::move(spaces);
  std::vector<std::string> ids;
  for (const SpaceRow& space : spaces_) {
    ids.push_back(space.id);
  }
  tree_.SetSpaces(ids);
  if (!loaded_ || shut_down_) {
    return;
  }
  if (!ids.empty() && containers_.KeepSpaces(ids)) {
    SaveContainers();
  }
  if (!ids.empty()) {
    const std::string& first = ids.front();
    const int64_t now = NowMs();
    // Spaces that rows point at but that are not here, each in sidebar order: its pinned tree, then Today.
    std::set<std::string> orphan_spaces;
    for (const TabNode* node : tree_.All()) {
      if (node->section != Section::kFavorite &&
          !tree_.HasSpace(node->space_id) &&
          !elsewhere.contains(node->space_id)) {
        orphan_spaces.insert(node->space_id);
      }
    }
    std::vector<std::string> orphan_tabs;
    std::vector<std::string> orphan_folders;
    for (const std::string& orphan : orphan_spaces) {
      for (const std::string& id : tree_.Pinned(orphan)) {
        if (const TabNode* node = tree_.Get(id); node && node->is_folder()) {
          orphan_folders.push_back(id);
        }
        for (const std::string& tab : tree_.TabsUnder(id)) {
          orphan_tabs.push_back(tab);
        }
      }
      for (const std::string& id : tree_.Today(orphan)) {
        orphan_tabs.push_back(id);
      }
    }
    for (const std::string& id : orphan_tabs) {
      const int end = static_cast<int>(tree_.Today(first).size());
      if (!tree_.Move(id, DropTarget::Today(first, end), now).has_value()) {
        LOG(WARNING) << "clu: a row of a removed space could not be kept";
      }
    }
    for (const std::string& id : orphan_folders) {
      // Their tabs went to Today above; nested folders went with their parent.
      if (tree_.Get(id)) {
        std::ignore = tree_.DeleteFolder(id, now);
      }
    }
  }
  // The rows first: ReplaceSpaces() keeps a space whose rows are still in the file.
  Commit();
  // A profile left with no space keeps its last mirror, for a lost Local State.
  if (!spaces_.empty()) {
    store_.AsyncCall(&CluStore::ReplaceSpaces)
        .WithArgs(spaces_, NowMs())
        .Then(base::BindOnce([](bool) {}));
  }
}

void CluModelService::OnLoaded(StoreLoad load) {
  profile_id_ = std::move(load.profile_id);
  persistent_ = load.persistent;
  recovered_ = std::move(load.recovered);
  recovery_toast_pending_ = recovered_.has_value();
  spaces_ = std::move(load.spaces);
  std::vector<std::string> space_ids;
  for (const SpaceRow& space : spaces_) {
    space_ids.push_back(space.id);
  }
  tree_.SetSpaces(std::move(space_ids));
  containers_ = CluContainers::FromJson(load.containers_json);
  recent_ = RecentState::FromJson(load.recent_json, NowMs());
  for (TabNode& node : load.tree.nodes) {
    // A container that is not here has no data either.
    node.container_id = containers_.Known(node.container_id);
  }
  tree_.Load(std::move(load.tree.nodes), std::move(load.space_states),
             std::move(load.groups));
  for (SplitRow& split : load.splits) {
    std::string id = split.id;
    splits_.emplace(std::move(id), std::move(split));
  }
  archive_after_hours_ = ArchiveAfterHours(load.archive_after_hours);
  unread_badge_off_ = std::set<std::string>(load.unread_badge_off.begin(),
                                            load.unread_badge_off.end());
  loaded_ = true;
  // Before any page loads, so nothing holds the storage that goes.
  EraseRemovedContainers();
  // The launch sweep runs before the first window shows its rows, and protects each space's restored tab.
  const std::vector<std::string> swept = Sweep(/*launch=*/true);
  launch_swept_.insert(swept.begin(), swept.end());
  sweep_timer_.Start(FROM_HERE, base::Milliseconds(kSweepIntervalMs), this,
                     &CluModelService::SweepTick);
  std::vector<base::OnceClosure> callbacks = std::move(on_loaded_);
  for (base::OnceClosure& callback : callbacks) {
    std::move(callback).Run();
  }
  ShowRecoveryToast();
  NotifyChanged();
}

void CluModelService::ShowRecoveryToast() {
  if (!recovery_toast_pending_ || windows_.empty() || !recovered_) {
    return;
  }
  recovery_toast_pending_ = false;
  std::string text = "Rio couldn’t read its saved data and started fresh";
  if (*recovered_ == "backup") {
    text = "Rio couldn’t read its saved data and restored a backup";
  } else if (*recovered_ == "newer") {
    text =
        "A newer Rio saved this data. Changes won’t be kept until you update";
  } else if (*recovered_ == "unsaved") {
    text = "Rio couldn’t update its saved data. Changes won’t be kept for now";
  }
  windows_.front()->LinkDataNotice(text);
}

void CluModelService::Commit() {
  write_timer_.Stop();
  Write();
  NotifyChanged();
}

void CluModelService::CommitSoon() {
  if (!write_timer_.IsRunning()) {
    write_timer_.Start(FROM_HERE, kWriteDebounce,
                       base::BindOnce(&CluModelService::Write,
                                      base::Unretained(this)));
  }
  NotifyChanged();
}

void CluModelService::WriteWaitingChanges() {
  if (write_timer_.IsRunning() || split_write_timer_.IsRunning()) {
    write_timer_.Stop();
    Write();
  }
}

void CluModelService::Write() {
  if (shut_down_ || !loaded_) {
    return;
  }
  ValidateSplits();
  if (replace_tabs_) {
    tree_.TouchAll();
  }
  TreeChanges changes = tree_.TakeChanges();
  StoreWrite write;
  if (replace_tabs_) {
    write.replace_tabs = true;
    for (const auto& [id, split] : splits_) {
      dirty_splits_.insert(id);
    }
  }
  std::set<std::string> splits = dirty_splits_;
  TakeSplitWrites(write);
  for (const std::string& id : changes.upserts) {
    if (const TabNode* node = tree_.Get(id)) {
      write.upserts.push_back(*node);
    }
  }
  for (const std::string& id : changes.deletes) {
    // A row on its way to another profile stays in this file until it is in that one.
    if (std::ranges::none_of(held_moves_, [&](const auto& move) {
          return std::ranges::contains(move.second, id);
        })) {
      write.deletes.push_back(id);
    }
  }
  for (const std::string& id : changes.group_upserts) {
    if (const TabGroup* group = tree_.GetGroup(id)) {
      write.group_upserts.push_back(*group);
    }
  }
  write.group_deletes.assign(changes.group_deletes.begin(),
                             changes.group_deletes.end());
  for (const std::string& space_id : changes.spaces) {
    write.spaces.emplace_back(space_id, tree_.SpaceState(space_id));
  }
  std::vector<StoreWrite::ArchiveBatch> archive = std::move(pending_archive_);
  pending_archive_.clear();
  // A tab that is back in the tree has no archive row to write (an earlier write that held it failed).
  for (StoreWrite::ArchiveBatch& batch : archive) {
    std::erase_if(batch.snapshots, [&](const ArchiveSnapshot& snap) {
      return tree_.Get(snap.archive_id) != nullptr;
    });
  }
  std::erase_if(archive, [](const StoreWrite::ArchiveBatch& batch) {
    return batch.snapshots.empty();
  });
  write.archive = archive;
  std::vector<ArchiveClaim> claims = std::move(pending_claims_);
  pending_claims_.clear();
  for (const ArchiveClaim& claim : claims) {
    write.archive_deletes.push_back(claim.archive_id);
  }
  if (write.empty()) {
    return;
  }
  retry_waits_ = false;
  if (std::exchange(replace_tabs_, false)) {
    replace_write_id_ = writes_posted_ + 1;
  }
  store_.AsyncCall(&CluStore::WriteOrReopen)
      .WithArgs(std::move(write), NowMs())
      .Then(base::BindOnce(&CluModelService::OnWritten,
                           weak_ptr_factory_.GetWeakPtr(), ++writes_posted_,
                           std::move(changes),
                           std::move(splits), std::move(archive),
                           std::move(claims)));
}

void CluModelService::OnWritten(int write_id,
                                TreeChanges changes,
                                std::set<std::string> splits,
                                std::vector<StoreWrite::ArchiveBatch> archive,
                                std::vector<ArchiveClaim> claims,
                                StoreWriteResult result) {
  writes_done_ = write_id;
  if (result == StoreWriteResult::kWritten) {
    write_failures_ = 0;
    if (saving_fails_) {
      saving_fails_ = false;
      NotifyChanged();
    }
    std::vector<std::pair<int, base::OnceClosure>> waiters =
        std::move(written_waiters_);
    written_waiters_.clear();
    for (auto& waiter : waiters) {
      if (waiter.first > write_id) {
        written_waiters_.push_back(std::move(waiter));
      } else {
        std::move(waiter.second).Run();
      }
    }
    for (const ArchiveClaim& claim : claims) {
      claimed_archive_.erase(claim.archive_id);
    }
    if (!archive.empty() || !claims.empty()) {
      BumpArchive();
    }
    return;
  }
  // The store rolled the batch back (a full disk, an I/O error): nothing of it is on disk, so all of it goes into the
  // next write, ahead of anything archived since.
  tree_.RestoreChanges(changes);
  retry_waits_ = true;
  replace_tabs_ = replace_tabs_ || write_id == replace_write_id_;
  for (auto& waiter : written_waiters_) {
    waiter.first = writes_posted_ + 1;
  }
  dirty_splits_.insert(splits.begin(), splits.end());
  archive.insert(archive.end(), std::make_move_iterator(pending_archive_.begin()),
                 std::make_move_iterator(pending_archive_.end()));
  pending_archive_ = std::move(archive);
  for (ArchiveClaim& claim : claims) {
    // Its tab was archived again under the same id: that row stays.
    if (claim.archive_id == claim.node_id && !tree_.Get(claim.node_id)) {
      continue;
    }
    pending_claims_.push_back(std::move(claim));
  }
  if (shut_down_) {
    return;
  }
  if (result != StoreWriteResult::kFailed) {
    RewriteStore(result);
    return;
  }
  write_failures_ = std::min(write_failures_ + 1, 6);
  if (write_failures_ == kFailuresToSay && !saving_fails_) {
    saving_fails_ = true;
    ToastFirstWindow("Rio can’t save its data. Check that the disk has space");
    NotifyChanged();
  }
  write_timer_.Start(FROM_HERE, kWriteDebounce * (1 << write_failures_),
                     base::BindOnce(&CluModelService::Write,
                                    base::Unretained(this)));
}

void CluModelService::RewriteStore(StoreWriteResult result) {
  replace_tabs_ = true;
  if (result == StoreWriteResult::kReopenedInMemory) {
    persistent_ = false;
    ToastFirstWindow("Rio can’t save its data. Changes won’t be kept for now");
  } else {
    ToastFirstWindow("Rio repaired its saved data. Your tabs are safe");
  }
  Commit();
  if (!spaces_.empty()) {
    store_.AsyncCall(&CluStore::ReplaceSpaces)
        .WithArgs(spaces_, NowMs())
        .Then(base::BindOnce([](bool) {}));
  }
  SaveArchiveAfterHours();
  SaveUnreadBadgeOff();
  SaveContainers();
  BumpArchive();
}

void CluModelService::ToastFirstWindow(const std::string& text) {
  if (!windows_.empty()) {
    windows_.front()->LinkDataNotice(text);
  }
}

void CluModelService::WhenWritten(base::OnceClosure callback) {
  if (!persistent_ || shut_down_) {
    return;
  }
  if (writes_done_ == writes_posted_ && !retry_waits_) {
    std::move(callback).Run();
    return;
  }
  // What a failed write held is in the write after it. Once that one is posted there may be no further write to wait
  // for.
  written_waiters_.emplace_back(
      retry_waits_ ? writes_posted_ + 1 : writes_posted_, std::move(callback));
}

void CluModelService::ReleaseMove(int move_id) {
  const auto it = held_moves_.find(move_id);
  if (it == held_moves_.end()) {
    return;
  }
  TreeChanges changes;
  changes.deletes.insert(it->second.begin(), it->second.end());
  held_moves_.erase(it);
  if (std::erase_if(recent_.moved_out, [&](const std::string& id) {
        return changes.deletes.contains(id);
      }) > 0) {
    SaveRecent();
  }
  // A row that came back meanwhile is written as it is, not deleted.
  tree_.RestoreChanges(changes);
  Commit();
}

void CluModelService::EndMovesTo(const CluModelService& other) {
  if (recent_.moved_out.empty() || !loaded_ || !other.loaded_ ||
      !held_moves_.empty()) {
    return;
  }
  std::vector<std::string> gone;
  // A folder comes before what it holds, so from the back every folder is empty by its turn. One that got other rows
  // since stays.
  for (size_t i = recent_.moved_out.size(); i-- > 0;) {
    const std::string& id = recent_.moved_out[i];
    const TabNode* node = tree_.Get(id);
    if (!node || !other.tree_.Get(id)) {
      continue;
    }
    if (node->is_tab()) {
      tree_.RemoveTab(id);
      gone.push_back(id);
    } else if (tree_.Children(id).empty()) {
      tree_.TakeSubtree(id);
      gone.push_back(id);
    }
  }
  if (gone.empty()) {
    return;
  }
  LOG(WARNING) << "clu: " << gone.size()
               << " rows of a move that was cut short left their old profile";
  std::erase_if(recent_.moved_out, [&](const std::string& id) {
    return std::ranges::contains(gone, id);
  });
  SaveRecent();
  Commit();
  DropPages(gone);
}

// static
void CluModelService::SettleMove(base::WeakPtr<CluModelService> source,
                                 int move_id,
                                 CluModelService& target) {
  target.WhenWritten(
      base::BindOnce(&CluModelService::ReleaseMove, source, move_id));
}

void CluModelService::ClaimArchived(const std::string& archive_id,
                                    const std::string& node_id) {
  claimed_archive_.insert(archive_id);
  pending_claims_.push_back({archive_id, node_id});
}

void CluModelService::DropClaimed(std::vector<ArchiveRow>& rows) const {
  std::erase_if(rows, [&](const ArchiveRow& row) {
    return claimed_archive_.contains(row.id);
  });
}

int64_t CluModelService::NowMs() const {
  return clock_->Now().InMillisecondsSinceUnixEpoch();
}

bool CluModelService::SetArchiveAfterHours(double hours) {
  if (!IsArchiveAfterHours(hours)) {
    return false;
  }
  archive_after_hours_ = static_cast<int>(hours);
  SaveArchiveAfterHours();
  NotifyChanged();
  Sweep(/*launch=*/false);
  return true;
}

void CluModelService::SaveArchiveAfterHours() {
  store_.AsyncCall(&CluStore::SetSetting)
      .WithArgs(std::string("tabs.archiveAfterHours"),
                base::NumberToString(archive_after_hours_), NowMs())
      .Then(base::BindOnce([](bool) {}));
}

bool CluModelService::UnreadBadgeShown(const std::string& tab_id) const {
  const TabNode* node = tree_.Get(tab_id);
  return node && node->section == Section::kFavorite &&
         !unread_badge_off_.contains(tab_id);
}

bool CluModelService::SetUnreadBadgeShown(const std::string& tab_id,
                                          bool shown) {
  const TabNode* node = tree_.Get(tab_id);
  if (!node || node->section != Section::kFavorite) {
    return false;
  }
  // Ids of rows that are gone drop out here, so the list stays within the cap.
  std::erase_if(unread_badge_off_,
                [&](const std::string& id) { return !tree_.Get(id); });
  if (shown) {
    unread_badge_off_.erase(tab_id);
  } else if (unread_badge_off_.size() < kMaxUnreadBadgeOff) {
    unread_badge_off_.insert(tab_id);
  }
  SaveUnreadBadgeOff();
  NotifyChanged();
  return true;
}

void CluModelService::SaveUnreadBadgeOff() {
  base::ListValue ids;
  for (const std::string& id : unread_badge_off_) {
    ids.Append(id);
  }
  store_.AsyncCall(&CluStore::SetSetting)
      .WithArgs(std::string(kUnreadBadgeOffKey),
                base::WriteJson(ids).value_or("[]"), NowMs())
      .Then(base::BindOnce([](bool) {}));
}

void CluModelService::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void CluModelService::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

void CluModelService::AddWindow(WindowLink* window) {
  if (!HasWindow(window)) {
    windows_.push_back(window);
  }
  if (loaded_) {
    ShowRecoveryToast();
  }
}

void CluModelService::RemoveWindow(WindowLink* window) {
  std::erase(windows_, window);
  if (pending_) {
    std::erase_if(pending_->active,
                  [&](const auto& entry) { return entry.first == window; });
    if (pending_->window == window) {
      pending_->window = nullptr;
    }
  }
}

bool CluModelService::HasWindow(WindowLink* window) const {
  return window && std::ranges::contains(windows_, window);
}

std::string CluModelService::IdOf(WindowLink* window) {
  return HasWindow(window) ? window->LinkWindowId() : std::string();
}

CluModelService::WindowLink* CluModelService::WindowById(
    const std::string& window_id) {
  for (WindowLink* window : windows_) {
    if (!window_id.empty() && window->LinkWindowId() == window_id) {
      return window;
    }
  }
  return windows_.empty() ? nullptr : windows_.front().get();
}

CluModelService::WindowLink* CluModelService::LiveWindow(WindowLink* window) {
  if (HasWindow(window)) {
    return window;
  }
  return windows_.empty() ? nullptr : windows_.front().get();
}

void CluModelService::NotifyChanged() {
  for (Observer& observer : observers_) {
    observer.OnModelChanged();
  }
}

void CluModelService::BumpArchive() {
  ++archive_revision_;
  NotifyChanged();
}

content::WebContents* CluModelService::FindContents(std::string_view node_id) {
  if (contents_index_) {
    const auto it = contents_index_->find(node_id);
    return it == contents_index_->end() ? nullptr : it->second.get();
  }
  for (WindowLink* window : windows_) {
    if (content::WebContents* contents = window->LinkContents(node_id)) {
      return contents;
    }
  }
  return nullptr;
}

CluModelService::ContentsIndexScope::ContentsIndexScope(CluModelService& model)
    : model_(model), previous_(model.contents_index_) {
  // The first window, and its first page, that has a row wins: FindContents' order.
  for (WindowLink* window : model_->windows_) {
    window->LinkEachContents(
        [this](std::string_view node_id, content::WebContents* contents) {
          index_.try_emplace(std::string(node_id), contents);
        });
  }
  model_->contents_index_ = &index_;
}

CluModelService::ContentsIndexScope::~ContentsIndexScope() {
  model_->contents_index_ = previous_;
}

CluModelService::WindowLink* CluModelService::WindowShowing(
    std::string_view node_id,
    WindowLink* except) {
  for (WindowLink* window : windows_) {
    if (window != except && window->LinkActiveNodeId() == node_id) {
      return window;
    }
  }
  return nullptr;
}

bool CluModelService::IsInSpace(std::string_view node_id,
                                std::string_view space_id) const {
  const TabNode* node = tree_.Get(node_id);
  return node && node->is_tab() &&
         (node->section == Section::kFavorite || node->space_id == space_id);
}

CluModelService::PageCapture::PageCapture() = default;
CluModelService::PageCapture::PageCapture(const PageCapture&) = default;
CluModelService::PageCapture& CluModelService::PageCapture::operator=(
    const PageCapture&) = default;
CluModelService::PageCapture::~PageCapture() = default;

// static
CluModelService::PageCapture CluModelService::Capture(
    content::WebContents* contents) {
  PageCapture capture;
  capture.url = PageUrl(contents);
  capture.title = CleanTitle(base::UTF16ToUTF8(contents->GetTitle()));
  capture.nav_state = CaptureNavState(contents);
  return capture;
}

ArchiveSnapshot CluModelService::SnapshotOf(
    const TabNode& node,
    const std::optional<PageCapture>& closed_page) {
  ArchiveSnapshot snap;
  // The row's own id: a page Chromium restores later carries it (clu_row_stamp.h) and finds this row
  // (ReclaimArchived). A row is archived once; restoring it brings it back under the same id (InsertRestored).
  snap.archive_id = node.id;
  snap.space_id = node.space_id;
  snap.split_id = node.split_id;
  snap.container_id = node.container_id;
  content::WebContents* contents = closed_page ? nullptr : FindContents(node.id);
  if (closed_page) {
    snap.url = closed_page->url;
    snap.title = closed_page->title;
    snap.nav_state = closed_page->nav_state;
  } else if (contents) {
    const PageCapture capture = Capture(contents);
    snap.url = capture.url;
    snap.title = capture.title;
    snap.nav_state = capture.nav_state;
  } else {
    snap.url = node.url;
    snap.title = node.title;
    snap.nav_state = node.nav_state;
  }
  if (!IsRestorableTabUrl(snap.url)) {
    snap.url = node.url;
  }
  if (node.title_override && !node.title_override->empty()) {
    snap.title = *node.title_override;
  }
  if (node.anchored()) {
    snap.section = node.section;
    snap.parent_id = node.parent_id;
    snap.position = node.position;
    snap.pinned_url = node.pinned_url.value_or(node.url);
    snap.title_override = node.title_override;
    snap.custom_icon = node.custom_icon;
  }
  return snap;
}

std::optional<std::string> CluModelService::NextActiveFor(
    WindowLink* window,
    const RemovedRow& removed,
    const std::set<std::string>& gone) {
  const std::string space_id = window->LinkSpaceId();
  const bool same_space = removed.node.section == Section::kFavorite ||
                          removed.node.space_id == space_id;
  std::vector<std::string> siblings;
  if (same_space) {
    for (const std::string& id : removed.siblings) {
      const TabNode* node = tree_.Get(id);
      if (id == removed.node.id || (node && node->is_tab())) {
        siblings.push_back(id);
      }
    }
  }
  return NextActive(siblings, removed.node.id, gone, window->LinkMru(),
                    [&](std::string_view id) {
                      return IsInSpace(id, space_id) &&
                             !pending_ids_.contains(std::string(id)) &&
                             !WindowShowing(id, window);
                    });
}

void CluModelService::DropPages(const std::vector<std::string>& ids) {
  const std::vector<raw_ptr<WindowLink>> windows = windows_;
  for (WindowLink* window : windows) {
    if (!HasWindow(window)) {
      continue;
    }
    for (const std::string& id : ids) {
      window->LinkDropPage(id);
    }
    window->LinkRowsRemoved(ids);
  }
}

void CluModelService::DeleteSpaceRows(const std::string& space_id, bool keep) {
  CommitClear();
  DeletedSpace space;
  if (keep) {
    space.space_id = space_id;
    for (const TabNode* node : tree_.All()) {
      if (node->section != Section::kFavorite && node->space_id == space_id) {
        space.nodes.push_back(*node);
      }
    }
    for (const TabGroup* group : tree_.Groups()) {
      if (group->space_id == space_id) {
        space.groups.push_back(*group);
      }
    }
    for (const auto& [id, split] : splits_) {
      if (split.space_id == space_id) {
        space.splits.push_back(split);
      }
    }
    space.state = tree_.SpaceState(space_id);
    space.default_container = containers_.SpaceDefault(space_id);
  }
  std::vector<std::string> tabs;
  for (const std::string& id : tree_.Pinned(space_id)) {
    for (const std::string& tab : tree_.TabsUnder(id)) {
      tabs.push_back(tab);
    }
  }
  for (const std::string& id : tree_.Today(space_id)) {
    tabs.push_back(id);
  }
  ArchiveRows(tabs, ArchiveReason::kDelete);
  if (keep) {
    if (!tabs.empty()) {
      std::ignore = closed_.Pop();
    }
    // Not before its rows: after a restart the newer of the two is what Cmd+Shift+T brings back.
    space.deleted_at = NowMs();
    recent_.AddSpace(std::move(space));
    SaveRecent();
  }
  // What is left is folders and the space's state.
  std::ignore = tree_.TakeSpace(space_id, nullptr);
  Commit();
}

void CluModelService::NoteSpaceDeleted(const std::string& space_id) {
  closed_.PushSpace(space_id);
  DropReopenToasts();
}

void CluModelService::SetSpaceRestorer(SpaceRestorer restorer) {
  space_restorer_ = std::move(restorer);
}

void CluModelService::RestoreSpaceRows(const std::string& space_id,
                                       base::OnceCallback<void(bool)> done) {
  std::optional<DeletedSpace> rows = recent_.TakeSpace(space_id);
  if (!rows) {
    std::move(done).Run(true);
    return;
  }
  SaveRecent();
  std::vector<std::string> tabs;
  for (const TabNode& node : rows->nodes) {
    if (node.is_tab()) {
      tabs.push_back(node.id);
    }
  }
  // Only what the archive still has: a tab restored or deleted there since is not part of the space any more.
  store_.AsyncCall(&CluStore::GetArchive)
      .WithArgs(std::move(tabs))
      .Then(base::BindOnce(
          [](base::WeakPtr<CluModelService> self, const std::string& space_id,
             DeletedSpace rows, base::OnceCallback<void(bool)> done,
             std::vector<ArchiveRow> archived) {
            if (!self || self->shut_down_) {
              std::move(done).Run(false);
              return;
            }
            self->DropClaimed(archived);
            std::set<std::string> back;
            for (const ArchiveRow& row : archived) {
              back.insert(row.id);
            }
            // Archived by a write that failed and is still to be tried again.
            for (const StoreWrite::ArchiveBatch& batch :
                 self->pending_archive_) {
              for (const ArchiveSnapshot& snap : batch.snapshots) {
                back.insert(snap.archive_id);
              }
            }
            const int64_t now = self->NowMs();
            for (TabNode& node : rows.nodes) {
              if (!node.is_tab()) {
                continue;
              }
              // The Today clock starts again, or the next sweep would take what the user just asked for.
              if (node.section == Section::kToday) {
                node.last_active_at = now;
              }
              // Read back after a restart: what the row shows is in the archive.
              if (const auto row = std::ranges::find(archived, node.id,
                                                     &ArchiveRow::id);
                  node.url.empty() && row != archived.end()) {
                node.url = row->url;
                node.title = row->title;
                node.pinned_url = row->pinned_url;
                node.title_override = row->title_override;
                node.custom_icon = row->custom_icon;
                node.container_id = row->container_id;
                node.nav_state = row->nav_state;
                node.last_active_at = node.created_at = now;
                if (node.anchored() && !node.pinned_url) {
                  node.pinned_url = row->url;
                }
              }
            }
            std::erase_if(rows.nodes, [&](const TabNode& node) {
              return node.is_tab() && (!back.contains(node.id) ||
                                       !IsRestorableTabUrl(node.url));
            });
            // Their split went with them; two of its tabs make it again.
            std::map<std::string,
                     std::vector<std::pair<std::string, std::string>>>
                splits;
            for (TabNode& node : rows.nodes) {
              // A container removed since is gone with its data.
              if (!node.container_id.empty() &&
                  self->containers_.Known(node.container_id).empty()) {
                node.container_id.clear();
                node.nav_state.reset();
              }
              if (node.split_id) {
                splits[*node.split_id].emplace_back(node.id, node.id);
                node.split_id.reset();
              }
            }
            for (const std::string& id :
                 self->tree_.AddNodes(std::move(rows.nodes),
                                      std::move(rows.groups))) {
              if (back.contains(id)) {
                self->ClaimArchived(id, id);
              }
            }
            self->tree_.SetSpaceState(space_id, std::move(rows.state));
            for (const auto& [split_id, panes] : splits) {
              const auto saved =
                  std::ranges::find(rows.splits, split_id, &SplitRow::id);
              self->RemakeSplit(saved == rows.splits.end() ? nullptr : &*saved,
                                panes);
            }
            self->Commit();
            self->BumpArchive();
            if (!self->containers_.Known(rows.default_container).empty()) {
              self->SetSpaceContainer(space_id, rows.default_container);
            }
            std::move(done).Run(true);
          },
          weak_ptr_factory_.GetWeakPtr(), space_id, std::move(*rows),
          std::move(done)));
}

base::expected<void, TreeError> CluModelService::DeleteFolder(
    const std::string& folder_id,
    WindowLink* window) {
  MovedRows rows = CopySubtree(folder_id);
  base::expected<std::vector<std::string>, TreeError> deleted =
      tree_.DeleteFolder(folder_id, NowMs());
  if (!deleted.has_value()) {
    return base::unexpected(deleted.error());
  }
  Commit();
  if (HasWindow(window)) {
    // A Clear that still waits has the Undo.
    CommitClear();
    undo_step_ = std::move(rows.nodes);
    undo_groups_ = std::move(rows.groups);
    undo_new_group_.clear();
    undo_until_ = 0;
    window->LinkToast("Folder deleted", "archive.undoClear");
  }
  return base::ok();
}

void CluModelService::OfferFavoriteUndo(const TabNode& favorite,
                                        WindowLink* window) {
  if (HasWindow(window)) {
    CommitClear();
    undo_step_ = {favorite};
    undo_groups_.clear();
    undo_new_group_.clear();
    undo_until_ = 0;
    window->LinkToast("Removed from Favorites", "archive.undoClear");
  }
}

CluModelService::MovedRows CluModelService::CopyLayout(
    const std::string& space_id) const {
  MovedRows rows;
  std::vector<std::string> stack = tree_.Today(space_id);
  const std::vector<std::string>& pinned = tree_.Pinned(space_id);
  stack.insert(stack.end(), pinned.begin(), pinned.end());
  std::ranges::reverse(stack);
  while (!stack.empty()) {
    const TabNode* node = tree_.Get(stack.back());
    stack.pop_back();
    if (!node) {
      continue;
    }
    rows.nodes.push_back(*node);
    if (node->is_folder()) {
      const std::vector<std::string>& children = tree_.Children(node->id);
      stack.insert(stack.end(), children.rbegin(), children.rend());
    }
  }
  for (const TabGroup* group : tree_.Groups()) {
    if (group->space_id == space_id) {
      rows.groups.push_back(*group);
    }
  }
  return rows;
}

void CluModelService::OfferLayoutUndo(MovedRows before,
                                      const std::string& new_group,
                                      const std::string& text,
                                      WindowLink* window) {
  if (!HasWindow(window)) {
    return;
  }
  CommitClear();
  undo_step_ = std::move(before.nodes);
  undo_groups_ = std::move(before.groups);
  undo_new_group_ = new_group;
  undo_until_ = NowMs() + kLayoutUndo.InMilliseconds();
  window->LinkToast(text, "archive.undoClear");
}

bool CluModelService::RunUndoStep() {
  const std::vector<TabNode> nodes = std::exchange(undo_step_, {});
  const std::vector<TabGroup> groups = std::exchange(undo_groups_, {});
  const std::string new_group = std::exchange(undo_new_group_, {});
  const int64_t until = std::exchange(undo_until_, 0);
  const int64_t now = NowMs();
  if (nodes.empty() || (until > 0 && now > until)) {
    return false;
  }
  bool changed = false;
  // A group that came out of the folder goes back in with its tabs, below.
  for (const TabGroup& group : groups) {
    tree_.Ungroup(group.id);
  }
  tree_.Ungroup(new_group);
  // Tabs opened on top of Today since stay on top.
  std::map<std::string, int> on_top;
  for (const TabNode& node : nodes) {
    if (node.section != Section::kToday || on_top.contains(node.space_id)) {
      continue;
    }
    int& count = on_top[node.space_id];
    for (const std::string& id : tree_.Today(node.space_id)) {
      if (std::ranges::contains(nodes, id, &TabNode::id)) {
        break;
      }
      ++count;
    }
  }
  for (const TabNode& node : nodes) {
    // Each list's rows come in their order, so each finds its old index.
    DropTarget target = DropTarget::Favorite(node.position);
    if (node.section == Section::kPinned) {
      const bool parent = !node.parent_id.empty() && tree_.Get(node.parent_id);
      target = DropTarget::Pinned(node.space_id,
                                  parent ? node.parent_id : std::string(),
                                  node.position);
    } else if (node.section == Section::kToday) {
      target = DropTarget::Today(node.space_id,
                                 node.position + on_top[node.space_id]);
    }
    if (node.is_folder() && tree_.Get(node.id)) {
      changed = tree_.Move(node.id, target, now).has_value() || changed;
      continue;
    }
    if (node.is_folder()) {
      if (!tree_
               .CreateFolder(target.space_id, target.parent_id,
                             node.title_override.value_or(kDefaultFolderName),
                             target.index, now, node.id)
               .has_value()) {
        continue;
      }
      TabNode* folder = tree_.Mutable(node.id);
      folder->collapsed = node.collapsed;
      folder->custom_icon = node.custom_icon;
      changed = true;
      continue;
    }
    // A tab closed since stays closed.
    const TabNode* current = tree_.Get(node.id);
    const bool other_section = current && current->section != node.section;
    if (!current || !tree_.Move(node.id, target, now).has_value()) {
      continue;
    }
    changed = true;
    if (!other_section) {
      continue;
    }
    TabNode* tab = tree_.Mutable(node.id);
    tab->pinned_url = node.pinned_url;
    tab->title_override = node.title_override;
    if (tab->section == Section::kPinned) {
      tab->custom_icon = node.custom_icon;
    }
  }
  for (const TabGroup& group : groups) {
    std::vector<std::string> members;
    for (const TabNode& node : nodes) {
      if (node.group_id == group.id && tree_.Get(node.id)) {
        members.push_back(node.id);
      }
    }
    if (tree_.CreateGroup(members, group.name, group.color, now, group.id)
            .has_value()) {
      tree_.MutableGroup(group.id)->collapsed = group.collapsed;
    }
  }
  Commit();
  for (WindowLink* window : windows_) {
    window->LinkDropToasts("archive.undoClear");
  }
  return changed;
}

void CluModelService::DropReopenToasts() {
  for (WindowLink* window : windows_) {
    window->LinkDropToasts("archive.reopenClosed");
  }
}

CluModelService::MovedRows CluModelService::TakeSpaceRows(
    const std::string& space_id) {
  CommitClear();
  MovedRows rows;
  rows.nodes = tree_.TakeSpace(space_id, &rows.state, &rows.groups);
  rows.move_id = ++next_move_id_;
  std::vector<std::string>& held = held_moves_[rows.move_id];
  std::vector<std::string> tabs;
  for (const TabNode& node : rows.nodes) {
    held.push_back(node.id);
    if (node.is_tab()) {
      tabs.push_back(node.id);
      reopen_overrides_.erase(node.id);
    }
  }
  Commit();
  DropPages(tabs);
  return rows;
}

void CluModelService::AddSpaceRows(const std::string& space_id,
                                   MovedRows rows) {
  for (TabNode& node : rows.nodes) {
    // The page comes back in this profile at the row's URL, without history.
    node.space_id = node.section == Section::kFavorite ? std::string()
                                                       : space_id;
    node.nav_state.reset();
    // Containers belong to the other profile.
    node.container_id.clear();
  }
  // The move is the other model's to end (SettleMove()).
  rows.move_id = 0;
  ReturnSpaceRows(space_id, std::move(rows));
}

void CluModelService::ReturnSpaceRows(const std::string& space_id,
                                      MovedRows rows) {
  tree_.AddNodes(std::move(rows.nodes), std::move(rows.groups));
  if (tree_.Get(rows.state.active_tab_id) == nullptr) {
    // The rest of a move that was cut short brings no active tab: the space keeps the one it has here.
    rows.state.active_tab_id = tree_.SpaceState(space_id).active_tab_id;
  }
  tree_.SetSpaceState(space_id, std::move(rows.state));
  Commit();
  ReleaseMove(rows.move_id);
}

CluModelService::MovedRows CluModelService::TakeSubtree(
    const std::string& node_id) {
  CommitClear();
  MovedRows rows;
  rows.nodes = tree_.TakeSubtree(node_id, &rows.groups);
  rows.move_id = ++next_move_id_;
  for (const TabNode& node : rows.nodes) {
    recent_.moved_out.push_back(node.id);
  }
  SaveRecent();
  std::vector<std::string>& held = held_moves_[rows.move_id];
  std::vector<std::string> tabs;
  for (const TabNode& node : rows.nodes) {
    held.push_back(node.id);
    if (node.is_tab()) {
      tabs.push_back(node.id);
      reopen_overrides_.erase(node.id);
    }
  }
  Commit();
  DropPages(tabs);
  return rows;
}

CluModelService::MovedRows CluModelService::CopySubtree(
    const std::string& node_id) const {
  MovedRows rows;
  const TabNode* root = tree_.Get(node_id);
  if (!root) {
    return rows;
  }
  // Pre-order, as CluTabTree::TakeSubtree() gives them: a folder before what it holds.
  std::vector<const TabNode*> stack = {root};
  while (!stack.empty()) {
    const TabNode* node = stack.back();
    stack.pop_back();
    rows.nodes.push_back(*node);
    if (node->is_folder()) {
      const std::vector<std::string>& children = tree_.Children(node->id);
      for (auto it = children.rbegin(); it != children.rend(); ++it) {
        if (const TabNode* child = tree_.Get(*it)) {
          stack.push_back(child);
        }
      }
    }
  }
  // A group never leaves its list, so one that shows here is here whole; only the root's own can reach past it.
  std::set<std::string> groups;
  for (const TabNode& node : rows.nodes) {
    const TabGroup* group = node.id == node_id || node.group_id.empty()
                                ? nullptr
                                : tree_.GetGroup(node.group_id);
    if (group && groups.insert(group->id).second) {
      rows.groups.push_back(*group);
    }
  }
  return rows;
}

base::expected<void, TreeError> CluModelService::CanAddSubtree(
    const MovedRows& rows,
    const DropTarget& target) const {
  if (rows.nodes.empty()) {
    return base::unexpected(TreeError::kNotFound);
  }
  const TabNode& root = rows.nodes.front();
  // Every row must be one this tree can take as it is: a new id and, for a tab, a URL a row may hold. Otherwise an
  // insert would fail after the rows left the other profile.
  for (const TabNode& node : rows.nodes) {
    if (tree_.Get(node.id)) {
      return base::unexpected(TreeError::kBadTarget);
    }
    if (node.is_tab() && !IsRestorableTabUrl(node.url) &&
        !(node.pinned_url && IsRestorableTabUrl(*node.pinned_url))) {
      return base::unexpected(TreeError::kBadUrl);
    }
  }
  if (target.section == Section::kFavorite) {
    if (root.is_folder()) {
      return base::unexpected(TreeError::kFolderNotAllowed);
    }
    if (tree_.Favorites().size() >= static_cast<size_t>(kMaxFavorites)) {
      return base::unexpected(TreeError::kFavoritesFull);
    }
    return base::ok();
  }
  if (!tree_.HasSpace(target.space_id)) {
    return base::unexpected(TreeError::kBadTarget);
  }
  if (root.is_folder() && target.section != Section::kPinned) {
    return base::unexpected(TreeError::kFolderNotAllowed);
  }
  if (!target.parent_id.empty()) {
    const TabNode* parent = tree_.Get(target.parent_id);
    if (!parent || !parent->is_folder() ||
        parent->space_id != target.space_id) {
      return base::unexpected(TreeError::kBadTarget);
    }
  }
  if (root.is_folder()) {
    // Folder levels the subtree brings: the root is 1, each nested folder adds one.
    std::map<std::string, int> level;
    int height = 0;
    for (const TabNode& node : rows.nodes) {
      if (!node.is_folder()) {
        continue;
      }
      const auto parent = level.find(node.parent_id);
      const int at = parent == level.end() ? 1 : parent->second + 1;
      level[node.id] = at;
      height = std::max(height, at);
    }
    const int base_depth =
        target.parent_id.empty() ? 0 : tree_.Depth(target.parent_id);
    if (base_depth + height > kMaxFolderDepth) {
      return base::unexpected(TreeError::kTooDeep);
    }
  }
  return base::ok();
}

base::expected<void, TreeError> CluModelService::AddSubtree(
    MovedRows rows,
    const DropTarget& target) {
  base::expected<void, TreeError> allowed = CanAddSubtree(rows, target);
  if (!allowed.has_value()) {
    return allowed;
  }
  const int64_t now = NowMs();
  const std::string root_id = rows.nodes.front().id;
  // Each node goes in through the tree's own inserts, so the move table sets pinned URLs and the Today clock.
  for (const TabNode& node : rows.nodes) {
    const bool root = node.id == root_id;
    DropTarget at = target;
    if (!root) {
      at = DropTarget::Pinned(target.space_id, node.parent_id,
                              static_cast<int>(
                                  tree_.Children(node.parent_id).size()));
    }
    if (node.is_folder()) {
      std::ignore = tree_.CreateFolder(
          at.space_id, at.parent_id,
          node.title_override.value_or(kDefaultFolderName), at.index, now,
          node.id);
      if (TabNode* folder = tree_.Mutable(node.id)) {
        folder->collapsed = node.collapsed;
        folder->custom_icon = node.custom_icon;
      }
      continue;
    }
    NewTab init;
    init.id = node.id;
    // A row that stays anchored keeps its pinned URL (the move table), not the page it wandered to.
    const bool stays_anchored = at.section != Section::kToday;
    init.url = stays_anchored && node.pinned_url &&
                       IsRestorableTabUrl(*node.pinned_url)
                   ? *node.pinned_url
                   : node.url;
    if (!IsRestorableTabUrl(init.url) && node.pinned_url) {
      init.url = *node.pinned_url;
    }
    init.title = node.title;
    init.muted = node.muted;
    init.last_active_at = now;
    if (!tree_.InsertTab(init, at, now).has_value()) {
      // CanAddSubtree() allowed it, so this never runs in practice. The row has left its profile by now: any place
      // here is better than none.
      const std::string space_id =
          FindSpace(target.space_id) ? target.space_id : default_space_id();
      if (!tree_.InsertTab(init, DropTarget::Today(space_id, 0), now)
               .has_value()) {
        LOG(ERROR) << "clu: a moved tab found no place";
        continue;
      }
    }
    if (TabNode* tab = tree_.Mutable(node.id)) {
      tab->title_override = node.title_override;
      if (tab->section == Section::kPinned) {
        tab->custom_icon = node.custom_icon;
      }
    }
  }
  // The tab groups inside a folder come with it.
  for (const TabGroup& group : rows.groups) {
    std::vector<std::string> members;
    for (const TabNode& node : rows.nodes) {
      if (node.group_id == group.id && node.id != root_id) {
        members.push_back(node.id);
      }
    }
    if (tree_.CreateGroup(members, group.name, group.color, now, group.id)
            .has_value()) {
      tree_.MutableGroup(group.id)->collapsed = group.collapsed;
    }
  }
  Commit();
  return base::ok();
}

void CluModelService::FallBack(const std::vector<RemovedRow>& removed) {
  std::set<std::string> gone;
  std::vector<std::string> ids;
  for (const RemovedRow& row : removed) {
    gone.insert(row.node.id);
    ids.push_back(row.node.id);
  }
  // Copied: a window may close while it activates.
  const std::vector<raw_ptr<WindowLink>> windows = windows_;
  for (WindowLink* window : windows) {
    if (!HasWindow(window)) {
      continue;
    }
    const std::string active = window->LinkActiveNodeId();
    const auto it = std::ranges::find_if(
        removed, [&](const RemovedRow& row) { return row.node.id == active; });
    if (it != removed.end()) {
      window->LinkActivate(NextActiveFor(window, *it, gone));
    }
  }
  for (WindowLink* window : windows) {
    if (!HasWindow(window)) {
      continue;
    }
    for (const std::string& id : ids) {
      window->LinkDropPage(id);
    }
    window->LinkRowsRemoved(ids);
  }
}

void CluModelService::CloseRow(const std::string& node_id,
                               std::optional<PageCapture> closed_page) {
  const TabNode* node = tree_.Get(node_id);
  if (!node || !node->is_tab()) {
    return;
  }
  if (!node->anchored()) {
    ArchiveRowsWith({node_id}, ArchiveReason::kClose, closed_page);
    return;
  }
  // The row stays, loses its page and history, and reads as its pinned URL again. Cmd+Shift+T brings back the
  // last URL and history.
  RemovedRow row;
  row.node = *node;
  row.siblings = tree_.ListOf(*node);
  if (!closed_page) {
    if (content::WebContents* contents = FindContents(node_id)) {
      closed_page = Capture(contents);
    }
  }
  closed_.PushAnchored(node_id, closed_page ? closed_page->url : node->url,
                       closed_page ? closed_page->nav_state : std::nullopt);
  DropReopenToasts();
  TabNode* mutable_node = tree_.Mutable(node_id);
  mutable_node->url = mutable_node->pinned_url.value_or(mutable_node->url);
  mutable_node->nav_state.reset();
  Commit();
  FallBack({row});
}

void CluModelService::ArchiveRows(const std::vector<std::string>& node_ids,
                                  ArchiveReason reason,
                                  WindowLink* undo_in) {
  size_t favorites = 0;
  size_t pinned = 0;
  for (const std::string& id : node_ids) {
    const TabNode* node = tree_.Get(id);
    if (node && node->is_tab() && node->anchored()) {
      ++(node->section == Section::kFavorite ? favorites : pinned);
    }
  }
  ArchiveRowsWith(node_ids, reason, std::nullopt);
  if (favorites + pinned == 0 || !HasWindow(undo_in)) {
    return;
  }
  undo_in->LinkToast(node_ids.size() > 1
                         ? base::StrCat({"Archived ", TabCount(node_ids.size())})
                     : favorites > 0 ? std::string("Favorite removed")
                                     : std::string("Pinned tab removed"),
                     "archive.reopenClosed");
}

void CluModelService::ArchiveRowsWith(
    const std::vector<std::string>& node_ids,
    ArchiveReason reason,
    const std::optional<PageCapture>& closed_page) {
  std::vector<std::string> ids;
  for (const std::string& id : node_ids) {
    const TabNode* node = tree_.Get(id);
    if (node && node->is_tab() && !std::ranges::contains(ids, id)) {
      ids.push_back(id);
    }
  }
  if (ids.empty()) {
    return;
  }
  std::vector<ArchiveSnapshot> today;
  std::vector<ArchiveSnapshot> anchored;
  for (const std::string& id : ids) {
    const TabNode* node = tree_.Get(id);
    // A page that already closed is the only row of its batch.
    (node->anchored() ? anchored : today)
        .push_back(SnapshotOf(*node, closed_page));
  }
  const int64_t now = NowMs();
  // One close is one step back, whether it held Today rows, anchored ones or both.
  std::vector<std::string> closed_ids;
  ArchiveReason closed_reason = ArchiveReason::kDelete;
  if (reason != ArchiveReason::kAuto) {
    for (const ArchiveSnapshot& snap : today) {
      closed_ids.push_back(snap.archive_id);
      closed_reason = reason;
    }
  }
  for (const ArchiveSnapshot& snap : anchored) {
    closed_ids.push_back(snap.archive_id);
  }
  if (!closed_ids.empty()) {
    DropReopenToasts();
  }
  // The groups they were in, without the rows that leave no way back.
  std::vector<ClosedGroup> groups = GroupsOf(ids);
  // The archive's rows name neither their group nor how their split stood, so both are kept beside them: for a restore
  // from the archive, of the rows the sweep took, and after a restart.
  std::vector<SplitRow> splits;
  for (const auto& [split_id, split] : splits_) {
    if (std::ranges::count_if(split.tab_ids, [&](const std::string& id) {
          return std::ranges::contains(ids, id);
        }) >= 2) {
      splits.push_back(split);
    }
  }
  if (!groups.empty() || !splits.empty() || !recent_.GroupsOf(ids).empty()) {
    recent_.NoteClosed(ids, groups, std::move(splits));
    SaveRecent();
  }
  for (ClosedGroup& group : groups) {
    std::erase_if(group.tab_ids, [&](const std::string& id) {
      return !std::ranges::contains(closed_ids, id);
    });
  }
  std::erase_if(groups, [](const ClosedGroup& group) {
    return group.tab_ids.empty();
  });
  closed_.PushRows(std::move(closed_ids), closed_reason, std::move(groups));
  for (auto& [batch, why] :
       {std::make_pair(&today, reason),
        std::make_pair(&anchored, ArchiveReason::kDelete)}) {
    if (batch->empty()) {
      continue;
    }
    for (const ArchiveSnapshot& snap : *batch) {
      // The row is new again: a restore of its old archive row no longer holds it.
      claimed_archive_.erase(snap.archive_id);
      std::erase_if(pending_claims_, [&](const ArchiveClaim& claim) {
        return claim.archive_id == snap.archive_id;
      });
    }
    // The archive rows go out with the tree's write below, in the transaction that deletes the tabs.
    pending_archive_.emplace_back(std::move(*batch), why, now);
  }
  std::vector<RemovedRow> removed;
  for (const std::string& id : ids) {
    pending_ids_.erase(id);
    if (std::optional<RemovedRow> row = tree_.RemoveTab(id)) {
      removed.push_back(std::move(*row));
    }
  }
  ++archive_revision_;
  Commit();
  FallBack(removed);
}

bool CluModelService::CloseGroup(const std::string& group_id) {
  const std::vector<std::string> ids = tree_.GroupTabs(group_id);
  if (ids.empty()) {
    return false;
  }
  ArchiveRows(ids, ArchiveReason::kClose);
  return true;
}

std::vector<ClosedGroup> CluModelService::GroupsOf(
    const std::vector<std::string>& ids) const {
  std::vector<ClosedGroup> out;
  for (const TabGroup* group : tree_.Groups()) {
    ClosedGroup closed;
    const std::vector<std::string> members = tree_.GroupTabs(group->id);
    for (const std::string& id : members) {
      if (std::ranges::contains(ids, id)) {
        closed.tab_ids.push_back(id);
      }
    }
    if (!closed.tab_ids.empty()) {
      closed.group = *group;
      closed.whole = closed.tab_ids.size() == members.size();
      out.push_back(std::move(closed));
    }
  }
  return out;
}

void CluModelService::SaveRecent() {
  if (shut_down_) {
    return;
  }
  store_.AsyncCall(&CluStore::SetSetting)
      .WithArgs(std::string(kRecentStateKey), recent_.ToJson(), NowMs())
      .Then(base::BindOnce([](bool) {}));
}

void CluModelService::RestoreGroups(const std::vector<ClosedGroup>& groups) {
  const int64_t now = NowMs();
  for (const ClosedGroup& closed : groups) {
    std::vector<std::string> rows;
    for (const std::string& id : closed.tab_ids) {
      if (const TabNode* node = tree_.Get(id);
          node && node->group_id.empty()) {
        rows.push_back(id);
      }
    }
    if (rows.empty()) {
      continue;
    }
    if (tree_.GetGroup(closed.group.id)) {
      std::ignore = tree_.AddToGroup(closed.group.id, rows, now);
    } else if (closed.whole) {
      // Open, whatever it was: the user just asked for these tabs.
      std::ignore = tree_.CreateGroup(rows, closed.group.name,
                                      closed.group.color, now, closed.group.id);
    }
  }
}

int CluModelService::ClearToday(const std::string& space_id,
                                WindowLink* window) {
  CommitClear();
  if (!tree_.HasSpace(space_id)) {
    return 0;
  }
  const std::vector<std::string> ids = tree_.Today(space_id);
  if (ids.empty()) {
    return 0;
  }
  undo_step_.clear();
  undo_groups_.clear();
  undo_new_group_.clear();
  PendingClear pending;
  pending.space_id = space_id;
  pending.window = window;
  pending.ids = ids;
  for (WindowLink* w : windows_) {
    const std::string active = w->LinkActiveNodeId();
    if (std::ranges::contains(ids, active)) {
      pending.active.emplace_back(w, active);
    }
  }
  pending_ = std::move(pending);
  pending_ids_ = std::set<std::string>(ids.begin(), ids.end());

  // Windows that showed a cleared tab show the space's most recent pinned tab no other window shows, else nothing.
  // A copy: a window that closes while it activates leaves pending_->active.
  const auto active_windows = pending_->active;
  for (const auto& [w, tab_id] : active_windows) {
    if (!HasWindow(w)) {
      continue;
    }
    std::vector<const TabNode*> pinned;
    for (const TabNode* node : tree_.All()) {
      if (node->is_tab() && node->section == Section::kPinned &&
          node->space_id == space_id && !WindowShowing(node->id, w)) {
        pinned.push_back(node);
      }
    }
    std::ranges::sort(pinned, [](const TabNode* a, const TabNode* b) {
      return a->last_active_at > b->last_active_at;
    });
    w->LinkActivate(pinned.empty() ? std::nullopt
                                   : std::optional<std::string>(pinned[0]->id));
  }
  clear_timer_.Start(FROM_HERE, kClearUndo,
                     base::BindOnce(&CluModelService::CommitClear,
                                    base::Unretained(this)));
  if (HasWindow(window)) {
    window->LinkToast(base::StrCat({"Cleared ", TabCount(ids.size())}),
                      "archive.undoClear");
  }
  NotifyChanged();
  return static_cast<int>(ids.size());
}

bool CluModelService::UndoClear() {
  if (!pending_) {
    return RunUndoStep();
  }
  PendingClear p = std::move(*pending_);
  pending_.reset();
  pending_ids_.clear();
  clear_timer_.Stop();
  // Tabs that left meanwhile (closed, moved) stay gone.
  std::vector<std::string> back;
  for (const std::string& id : p.ids) {
    const TabNode* node = tree_.Get(id);
    if (node && node->section == Section::kToday &&
        node->space_id == p.space_id) {
      back.push_back(id);
    }
  }
  for (const auto& [w, tab_id] : p.active) {
    if (HasWindow(w) && w->LinkSpaceId() == p.space_id &&
        std::ranges::contains(back, tab_id)) {
      w->LinkActivate(tab_id);
    }
  }
  if (WindowLink* window = HasWindow(p.window) ? p.window.get() : nullptr) {
    window->LinkDropToasts("archive.undoClear");
    window->LinkToast(base::StrCat({"Restored ", TabCount(back.size())}),
                      std::nullopt);
  }
  NotifyChanged();
  return true;
}

void CluModelService::CommitClear() {
  if (!pending_) {
    return;
  }
  PendingClear p = std::move(*pending_);
  pending_.reset();
  pending_ids_.clear();
  clear_timer_.Stop();
  // A cleared tab some window shows again goes back on the list instead.
  std::vector<std::string> ids;
  for (const std::string& id : p.ids) {
    if (tree_.Get(id) && !WindowShowing(id, nullptr)) {
      ids.push_back(id);
    }
  }
  if (ids.empty()) {
    NotifyChanged();
    return;
  }
  ArchiveRows(ids, ArchiveReason::kClear);
}

std::optional<std::pair<std::string, std::optional<std::string>>>
CluModelService::TakeReopenOverride(std::string_view node_id) {
  const auto it = reopen_overrides_.find(node_id);
  if (it == reopen_overrides_.end()) {
    return std::nullopt;
  }
  auto value = std::move(it->second);
  reopen_overrides_.erase(it);
  return value;
}

void CluModelService::ReopenClosed(WindowLink* window,
                                   base::OnceCallback<void(bool)> done) {
  // A Clear still showing its Undo is the newest close: Cmd+Shift+T undoes it.
  if (pending_) {
    std::move(done).Run(UndoClear());
    return;
  }
  ReopenNext(window, std::move(done));
}

void CluModelService::ReopenNext(WindowLink* window,
                                 base::OnceCallback<void(bool)> done) {
  // An Undo still showing is spent: a second press would bring back an older close.
  DropReopenToasts();
  for (std::optional<ClosedEntry> entry = closed_.Pop(); entry;
       entry = closed_.Pop()) {
    if (entry->kind == ClosedEntry::Kind::kRows) {
      store_.AsyncCall(&CluStore::GetArchive)
          .WithArgs(entry->archive_ids)
          .Then(base::BindOnce(&CluModelService::OnReopenRows,
                               weak_ptr_factory_.GetWeakPtr(), IdOf(window),
                               /*from_stack=*/true, std::move(done),
                               std::move(entry->groups)));
      return;
    }
    if (entry->kind == ClosedEntry::Kind::kSpace) {
      if (!space_restorer_) {
        continue;
      }
      space_restorer_.Run(
          entry->space_id,
          base::BindOnce(&CluModelService::OnSpaceRestored,
                         weak_ptr_factory_.GetWeakPtr(), entry->space_id,
                         IdOf(window), std::move(done)));
      return;
    }
    // An anchored close: the row comes back with its last URL and history. A row since removed or unpinned is stale.
    const TabNode* node = tree_.Get(entry->tab_id);
    WindowLink* target = LiveWindow(window);
    if (!node || !node->is_tab() || !node->anchored() || !target) {
      continue;
    }
    if (!FindContents(entry->tab_id)) {
      reopen_overrides_[entry->tab_id] =
          std::make_pair(entry->url, entry->nav_state);
    }
    target->LinkActivate(entry->tab_id);
    std::move(done).Run(true);
    return;
  }
  ReopenNewest(window, std::move(done));
}

void CluModelService::OnSpaceRestored(const std::string& space_id,
                                      const std::string& window_id,
                                      base::OnceCallback<void(bool)> done,
                                      bool restored) {
  WindowLink* window = WindowById(window_id);
  if (restored) {
    if (window) {
      window->LinkShowSpace(space_id);
    }
    std::move(done).Run(true);
    return;
  }
  const DeletedSpace* space = recent_.FindSpace(space_id);
  if (!space) {
    // It is back already, or another profile's that is gone.
    ReopenNext(window, std::move(done));
    return;
  }
  std::vector<std::string> tabs;
  std::vector<ClosedGroup> groups;
  for (const TabGroup& group : space->groups) {
    ClosedGroup closed;
    closed.group = group;
    closed.whole = true;
    groups.push_back(std::move(closed));
  }
  for (const TabNode& node : space->nodes) {
    if (!node.is_tab()) {
      continue;
    }
    tabs.push_back(node.id);
    for (ClosedGroup& closed : groups) {
      if (closed.group.id == node.group_id) {
        closed.tab_ids.push_back(node.id);
      }
    }
  }
  recent_.ForgetSpace(space_id);
  SaveRecent();
  store_.AsyncCall(&CluStore::GetArchive)
      .WithArgs(std::move(tabs))
      .Then(base::BindOnce(&CluModelService::OnReopenRows,
                           weak_ptr_factory_.GetWeakPtr(), IdOf(window),
                           /*from_stack=*/true, std::move(done),
                           std::move(groups)));
}

void CluModelService::ReopenNewest(WindowLink* window,
                                   base::OnceCallback<void(bool)> done) {
  // After a restart: the newest reopenable archive row or batch, never an auto row.
  store_.AsyncCall(&CluStore::NewestReopenable)
      .WithArgs(claimed_archive_)
      .Then(base::BindOnce(&CluModelService::OnReopenRows,
                           weak_ptr_factory_.GetWeakPtr(), IdOf(window),
                           /*from_stack=*/false, std::move(done),
                           std::vector<ClosedGroup>()));
}

void CluModelService::OnReopenRows(const std::string& window_id,
                                   bool from_stack,
                                   base::OnceCallback<void(bool)> done,
                                   std::vector<ClosedGroup> groups,
                                   std::vector<ArchiveRow> rows) {
  WindowLink* window = WindowById(window_id);
  // After a restart a deleted space is one step too, as long as nothing was closed after it.
  if (const DeletedSpace* space = recent_.NewestSpace();
      !from_stack && space && space_restorer_ &&
      (rows.empty() || space->deleted_at >= rows.front().archived_at)) {
    const std::string space_id = space->space_id;
    space_restorer_.Run(
        space_id, base::BindOnce(&CluModelService::OnSpaceRestored,
                                 weak_ptr_factory_.GetWeakPtr(), space_id,
                                 window_id, std::move(done)));
    return;
  }
  const bool found = !rows.empty();
  DropClaimed(rows);
  if (found && rows.empty() && !from_stack) {
    // Another restore took these while this one read: look past them.
    ReopenNewest(window, std::move(done));
    return;
  }
  if (rows.empty()) {
    // Every row of that entry was since restored, deleted or pruned: try the next one.
    if (from_stack) {
      ReopenNext(window, std::move(done));
    } else {
      std::move(done).Run(false);
    }
    return;
  }
  RestoreRows(std::move(rows), std::move(groups), window, std::move(done));
}

DropTarget CluModelService::RestoreTarget(const ArchiveRow& row,
                                          WindowLink* window) const {
  if (row.section == Section::kFavorite &&
      tree_.Favorites().size() < static_cast<size_t>(kMaxFavorites)) {
    return DropTarget::Favorite(row.position);
  }
  if (row.section == Section::kPinned && FindSpace(row.space_id)) {
    if (row.parent_id.empty()) {
      return DropTarget::Pinned(row.space_id, std::string(), row.position);
    }
    const TabNode* parent = tree_.Get(row.parent_id);
    if (parent && parent->is_folder() && parent->space_id == row.space_id) {
      return DropTarget::Pinned(row.space_id, row.parent_id, row.position);
    }
    // Its folder is gone: still pinned, after the rest.
    return DropTarget::Pinned(
        row.space_id, std::string(),
        static_cast<int>(tree_.Pinned(row.space_id).size()));
  }
  // A row goes back to its own space while that space exists, else to the window's space.
  std::string space_id = row.space_id;
  if (!FindSpace(space_id)) {
    space_id = window ? window->LinkSpaceId() : default_space_id();
  }
  if (!FindSpace(space_id)) {
    space_id = default_space_id();
  }
  return DropTarget::Today(space_id, 0);
}

std::optional<std::string> CluModelService::InsertRestored(
    const ArchiveRow& row,
    WindowLink* window) {
  const DropTarget target = RestoreTarget(row, window);
  const bool anchored = target.section != Section::kToday;
  NewTab init;
  // The row keeps the id its archive row has (the closed row's id) while no row holds it, so a copy of the page
  // Chromium restores later finds this row instead of making a second one.
  if (!tree_.Get(row.id)) {
    init.id = row.id;
  }
  init.url = anchored ? row.pinned_url.value_or(row.url) : row.url;
  init.title = row.title;
  init.container_id = containers_.Known(row.container_id);
  // A removed container's history stays behind with its data.
  if (init.container_id == row.container_id) {
    init.nav_state = row.nav_state;
  }
  const int64_t now = NowMs();
  init.last_active_at = now;
  base::expected<std::string, TreeError> id =
      tree_.InsertTab(init, target, now);
  if (!id.has_value()) {
    return std::nullopt;
  }
  if (anchored) {
    TabNode* node = tree_.Mutable(id.value());
    node->title_override = row.title_override;
    if (node->section == Section::kPinned) {
      node->custom_icon = row.custom_icon;
    }
    // It opens where it was left, as an anchored row that was only closed does (ReopenNext()).
    reopen_overrides_[id.value()] =
        std::make_pair(row.url, tree_.Get(id.value())->container_id ==
                                        row.container_id
                                    ? row.nav_state
                                    : std::nullopt);
  }
  ClaimArchived(row.id, id.value());
  return id.value();
}

void CluModelService::RestoreRows(std::vector<ArchiveRow> rows,
                                  std::vector<ClosedGroup> tab_groups,
                                  WindowLink* window,
                                  base::OnceCallback<void(bool)> done) {
  window = LiveWindow(window);
  std::vector<ArchiveRow> ok;
  bool refused = false;
  for (ArchiveRow& row : rows) {
    if (IsRestorableTabUrl(row.url)) {
      ok.push_back(std::move(row));
    } else {
      refused = true;
    }
  }
  // Anchored rows go back from the first place to the last, so each finds its index again. The others land at the top
  // of Today, so the last goes in first and the batch keeps its order. The first one shows. A split group comes back
  // as a split.
  std::vector<size_t> order;
  for (size_t i = 0; i < ok.size(); ++i) {
    if (RestoreTarget(ok[i], window).section != Section::kToday) {
      order.push_back(i);
    }
  }
  std::ranges::stable_sort(
      order, {}, [&](size_t i) { return ok[i].position; });
  for (size_t i = ok.size(); i-- > 0;) {
    if (!std::ranges::contains(order, i)) {
      order.push_back(i);
    }
  }
  std::vector<std::optional<std::string>> placed(ok.size());
  for (size_t i : order) {
    placed[i] = InsertRestored(ok[i], window);
  }
  std::optional<std::string> first;
  std::map<std::string, std::vector<std::pair<std::string, std::string>>> splits;
  std::vector<std::string> row_ids;
  std::map<std::string, std::string> placed_as;
  for (size_t i = 0; i < ok.size(); ++i) {
    if (!placed[i]) {
      continue;
    }
    if (!first) {
      first = placed[i];
    }
    row_ids.push_back(ok[i].id);
    placed_as[ok[i].id] = *placed[i];
    if (ok[i].group_id) {
      splits[*ok[i].group_id].emplace_back(ok[i].id, *placed[i]);
    }
  }
  for (const auto& [split_id, panes] : splits) {
    RemakeSplit(recent_.FindSplit(split_id), panes);
  }
  if (tab_groups.empty()) {
    // Restored from the archive, or after a restart.
    tab_groups = recent_.GroupsOf(row_ids);
  }
  for (ClosedGroup& closed : tab_groups) {
    for (std::string& id : closed.tab_ids) {
      if (const auto now_at = placed_as.find(id); now_at != placed_as.end()) {
        id = now_at->second;
      }
    }
  }
  RestoreGroups(tab_groups);
  Commit();
  if (first && window) {
    window->LinkActivate(first);
  }
  // Their archive rows went out with the write above; a list read from now on comes after it.
  if (first) {
    BumpArchive();
  }
  if (refused && window) {
    window->LinkToast("This page can't be restored", std::nullopt);
  }
  std::move(done).Run(first.has_value() || refused);
}

void CluModelService::ReclaimArchived(const std::string& row_id,
                                      base::OnceCallback<void(bool)> done) {
  if (!loaded_ || shut_down_ || !IsUuidV4(row_id)) {
    std::move(done).Run(false);
    return;
  }
  store_.AsyncCall(&CluStore::GetArchive)
      .WithArgs(std::vector<std::string>{row_id})
      .Then(base::BindOnce(
          [](base::WeakPtr<CluModelService> self, const std::string& row_id,
             base::OnceCallback<void(bool)> done,
             std::vector<ArchiveRow> rows) {
            if (self) {
              self->DropClaimed(rows);
            }
            const TabNode* node = self ? self->tree_.Get(row_id) : nullptr;
            // Without its tab the archive row is all there is: it stays.
            if (!node || rows.empty() || self->shut_down_ ||
                !IsRestorableTabUrl(rows[0].url)) {
              std::move(done).Run(false);
              return;
            }
            self->ClaimArchived(row_id, row_id);
            const std::string& space_id = rows[0].space_id;
            if (node->is_tab() && node->section == Section::kToday &&
                node->space_id != space_id && self->FindSpace(space_id)) {
              std::ignore = self->tree_.Move(
                  row_id, DropTarget::Today(space_id, 0), self->NowMs());
            }
            // The page Chromium brought back is in the profile's data (CluWindowState holds its load until `done`
            // runs): a tab that closed in a container is made again there, with its history.
            const std::string container =
                self->containers_.Known(rows[0].container_id);
            node = self->tree_.Get(row_id);
            const bool moves = node && node->is_tab() && !container.empty() &&
                               node->container_id != container;
            if (moves) {
              TabNode* row = self->tree_.Mutable(row_id);
              row->container_id = container;
              row->url = rows[0].url;
              row->nav_state = rows[0].nav_state;
            }
            self->Commit();
            self->BumpArchive();
            if (moves) {
              const std::vector<raw_ptr<WindowLink>> windows = self->windows_;
              for (WindowLink* window : windows) {
                if (self->HasWindow(window)) {
                  window->LinkReloadRow(row_id);
                }
              }
            }
            std::move(done).Run(true);
          },
          weak_ptr_factory_.GetWeakPtr(), row_id, std::move(done)));
}

void CluModelService::RestoreArchive(
    const std::string& archive_id,
    WindowLink* window,
    base::OnceCallback<void(std::optional<std::string>)> done) {
  store_.AsyncCall(&CluStore::GetArchive)
      .WithArgs(std::vector<std::string>{archive_id})
      .Then(base::BindOnce(
          [](base::WeakPtr<CluModelService> self, const std::string& window_id,
             base::OnceCallback<void(std::optional<std::string>)> done,
             std::vector<ArchiveRow> rows) {
            if (self) {
              self->DropClaimed(rows);
            }
            if (!self || rows.empty() || self->shut_down_) {
              std::move(done).Run("not-found");
              return;
            }
            if (!IsRestorableTabUrl(rows[0].url)) {
              // The row stays so it can be deleted.
              if (WindowLink* w = self->WindowById(window_id)) {
                w->LinkToast("This page can't be restored", std::nullopt);
              }
              std::move(done).Run("not-restorable");
              return;
            }
            self->RestoreRows(std::move(rows), {}, self->WindowById(window_id),
                              base::BindOnce(
                                  [](base::OnceCallback<void(
                                         std::optional<std::string>)> done,
                                     bool restored) {
                                    std::move(done).Run(
                                        restored ? std::nullopt
                                                 : std::optional<std::string>(
                                                       "not-found"));
                                  },
                                  std::move(done)));
          },
          weak_ptr_factory_.GetWeakPtr(), IdOf(window), std::move(done)));
}

void CluModelService::DeleteArchive(const std::string& archive_id,
                                    base::OnceCallback<void(bool)> done) {
  store_.AsyncCall(&CluStore::RemoveArchive)
      .WithArgs(std::vector<std::string>{archive_id})
      .Then(base::BindOnce(
          [](base::WeakPtr<CluModelService> self,
             base::OnceCallback<void(bool)> done, int removed) {
            if (self && removed > 0) {
              self->BumpArchive();
            }
            std::move(done).Run(removed > 0);
          },
          weak_ptr_factory_.GetWeakPtr(), std::move(done)));
}

void CluModelService::ClearArchiveBetween(int64_t begin,
                                          int64_t end,
                                          base::OnceCallback<void(int)> done) {
  recent_.ClearBetween(begin, end);
  SaveRecent();
  store_.AsyncCall(&CluStore::RemoveArchiveBetween)
      .WithArgs(begin, end)
      .Then(base::BindOnce(
          [](base::WeakPtr<CluModelService> self,
             base::OnceCallback<void(int)> done, int removed) {
            if (self && removed > 0) {
              self->BumpArchive();
            }
            std::move(done).Run(removed);
          },
          weak_ptr_factory_.GetWeakPtr(), std::move(done)));
}

std::vector<std::string> CluModelService::AddImportedRows(
    std::vector<TabNode> nodes) {
  if (!loaded_ || shut_down_ || nodes.empty()) {
    return {};
  }
  std::vector<std::string> added = tree_.AddNodes(std::move(nodes));
  if (!added.empty()) {
    Commit();
  }
  return added;
}

void CluModelService::AddImportedArchive(std::vector<ImportedArchive> rows) {
  if (!loaded_ || shut_down_ || rows.empty()) {
    return;
  }
  // A batch each: a batch has one time.
  for (ImportedArchive& row : rows) {
    std::vector<ArchiveSnapshot> one;
    one.push_back(std::move(row.snapshot));
    pending_archive_.emplace_back(std::move(one), row.reason, row.archived_at);
  }
  Commit();
}

void CluModelService::GetImportMap(
    std::string source,
    std::vector<std::string> keys,
    base::OnceCallback<void(std::map<std::string, std::string>)> done) {
  store_.AsyncCall(&CluStore::GetImportMap)
      .WithArgs(std::move(source), std::move(keys))
      .Then(std::move(done));
}

void CluModelService::PutImportMap(
    std::string source,
    std::vector<std::pair<std::string, std::string>> rows) {
  store_.AsyncCall(&CluStore::PutImportMap)
      .WithArgs(std::move(source), std::move(rows))
      .Then(base::BindOnce([](bool) {}));
}

void CluModelService::ListArchive(const std::string& query,
                                  const std::string& cursor,
                                  int limit,
                                  base::OnceCallback<void(ArchivePage)> done) {
  store_.AsyncCall(&CluStore::ListArchive)
      .WithArgs(query, cursor, limit)
      .Then(std::move(done));
}

void CluModelService::SweepTick() {
  Sweep(/*launch=*/false);
}

void CluModelService::NoticeAutoArchived() {
  if (auto_archived_ == 0 || shut_down_) {
    return;
  }
  const auto at = std::ranges::find_if(
      windows_, [](WindowLink* window) { return window->LinkUserPresent(); });
  if (at == windows_.end()) {
    // The timer starts again only from here, so nothing polls once the toast has shown.
    archive_notice_timer_.Start(FROM_HERE, kArchiveNoticePoll, this,
                                &CluModelService::NoticeAutoArchived);
    return;
  }
  (*at)->LinkNotice(AutoArchivedText(std::exchange(auto_archived_, 0)));
}

std::vector<std::string> CluModelService::Sweep(bool launch) {
  if (!loaded_ || shut_down_) {
    return {};
  }
  const int64_t now = NowMs();
  std::set<std::string> active;
  for (WindowLink* window : windows_) {
    active.insert(window->LinkActiveNodeId());
  }
  if (launch) {
    for (const std::string& space_id : tree_.spaces()) {
      active.insert(tree_.SpaceState(space_id).active_tab_id);
    }
  }
  // Today tabs by their idle time: the profile's, or the space's own (Privacy per space, beta.spacePrivacy).
  std::map<int, std::vector<SweepTab>> by_hours;
  for (const TabNode* node : tree_.All()) {
    if (!node->is_tab() || node->section != Section::kToday ||
        pending_ids_.contains(node->id)) {
      continue;
    }
    const SpaceRow* space = FindSpace(node->space_id);
    if (!space) {
      // It waits for its space (SetSpaces()).
      continue;
    }
    std::vector<SweepTab>& tabs =
        by_hours[space->archive_after_hours != 0
                     ? space->archive_after_hours
                     : archive_after_hours_];
    SweepTab tab;
    tab.id = node->id;
    tab.section = node->section;
    // A row never shown (an import, a repaired row) counts from when it was made, which outlives a relaunch.
    tab.last_active_at = node->last_active_at > 0 ? node->last_active_at
                                                  : node->created_at;
    tab.split_id = node->split_id;
    tab.held = active.contains(node->id);
    if (!tab.held) {
      if (content::WebContents* contents = FindContents(node->id)) {
        tab.held = contents->IsCurrentlyAudible() ||
                   contents->IsBeingCaptured() ||
                   contents->HasPictureInPictureVideo() ||
                   contents->HasPictureInPictureDocument();
      }
    }
    tabs.push_back(std::move(tab));
  }
  // SelectIdleTabs() keeps only the first-seen times of the tabs it was given, so each group works on its own copy.
  std::vector<std::string> ids;
  std::map<std::string, int64_t> first_seen_all;
  for (const auto& [hours, tabs] : by_hours) {
    const std::optional<int64_t> threshold = ArchiveAfterMs(hours);
    if (!threshold) {
      continue;
    }
    std::map<std::string, int64_t> first_seen = sweep_first_seen_;
    std::vector<std::string> idle =
        SelectIdleTabs(tabs, now, *threshold, first_seen);
    ids.insert(ids.end(), idle.begin(), idle.end());
    first_seen_all.merge(first_seen);
  }
  sweep_first_seen_ = std::move(first_seen_all);
  // A Rio that stays open for weeks has a backup from yesterday too, not only from its launch.
  if (!launch) {
    store_.AsyncCall(&CluStore::BackUpIfDue)
        .WithArgs(now)
        .Then(base::BindOnce([](bool) {}));
  }
  if (!ids.empty()) {
    ArchiveRows(ids, ArchiveReason::kAuto);
    auto_archived_ += ids.size();
    NoticeAutoArchived();
  }
  store_.AsyncCall(&CluStore::Prune)
      .WithArgs(now)
      .Then(base::BindOnce(
          [](base::WeakPtr<CluModelService> self, int removed) {
            if (self && removed > 0) {
              self->BumpArchive();
            }
          },
          weak_ptr_factory_.GetWeakPtr()));
  return ids;
}

void CluModelService::SetClockForTesting(const base::Clock* clock) {
  clock_ = clock ? clock : base::DefaultClock::GetInstance();
}

void CluModelService::SetStoreFailWritesForTesting(bool fail) {
  store_.AsyncCall(&CluStore::SetFailWritesForTesting).WithArgs(fail);
}

void CluModelService::PoisonStoreForTesting() {
  store_.AsyncCall(&CluStore::PoisonForTesting);
}

void CluModelService::FlushForTesting(base::OnceClosure done) {
  write_timer_.Stop();
  Write();
  store_.AsyncCall(&CluStore::Noop).Then(std::move(done));
}

}  // namespace clu
