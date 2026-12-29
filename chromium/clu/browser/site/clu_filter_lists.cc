// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/site/clu_filter_lists.h"

#include <algorithm>
#include <set>
#include <string>
#include <string_view>
#include <utility>

#include "base/files/file.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_util.h"
#include "base/files/important_file_writer.h"
#include "base/functional/bind.h"
#include "base/hash/sha1.h"
#include "base/location.h"
#include "base/no_destructor.h"
#include "base/path_service.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/task/thread_pool.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/net/system_network_context_manager.h"
#include "chrome/common/chrome_paths.h"
#include "clu/browser/settings/clu_settings_registry.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "services/network/public/mojom/fetch_api.mojom-shared.h"
#include "url/gurl.h"

namespace clu {

namespace {

constexpr base::FilePath::CharType kDirName[] =
    FILE_PATH_LITERAL("Filter Lists");
constexpr base::TimeDelta kMaxAge = base::Days(4);
constexpr base::TimeDelta kCheckEvery = base::Hours(6);
constexpr base::TimeDelta kFetchTimeout = base::Minutes(1);
constexpr size_t kMaxListBytes = 16 * 1024 * 1024;

constexpr net::NetworkTrafficAnnotationTag kTrafficAnnotation =
    net::DefineNetworkTrafficAnnotation("rio_filter_list", R"(
        semantics {
          sender: "Rio Filter Lists"
          description:
            "Reads a filter list the user added to Rio's ad and tracker "
            "blocker from the list's own address."
          trigger:
            "The user adds a list in Settings, Advanced, or updates the lists "
            "there; then every four days while the list is on."
          data: "None. No cookies or credentials are sent."
          destination: WEBSITE
        }
        policy {
          cookies_allowed: NO
          setting: "Remove the list, or turn it off, in Settings, Advanced."
          policy_exception_justification: "Not implemented."
        })");

std::string FileNameFor(const std::string& url) {
  return base::StrCat(
      {base::ToLowerASCII(base::HexEncode(base::SHA1HashString(url))), ".txt"});
}

// Keeps what came as the list's copy; false when it is no list. A page (a sign-in, a "not found") is none.
bool Save(const base::FilePath& path, const base::FilePath& fetched) {
  std::string text;
  const bool read =
      base::ReadFileToStringWithMaxSize(fetched, &text, kMaxListBytes);
  base::DeleteFile(fetched);
  const std::string_view start =
      base::TrimWhitespaceASCII(text, base::TRIM_LEADING);
  return read && !start.empty() && start.front() != '<' &&
         base::IsStringUTF8AllowingNoncharacters(text) &&
         base::CreateDirectory(path.DirName()) &&
         base::ImportantFileWriter::WriteFileAtomically(path, text);
}

}  // namespace

struct CluFilterLists::Loaded {
  CompiledFilters compiled;
  std::string version;
  struct Copy {
    int filters = 0;
    base::Time updated;
  };
  // The lists with a copy on this Mac.
  std::map<std::string, Copy> copies;
};

// static
CluFilterLists* CluFilterLists::Get() {
  static base::NoDestructor<CluFilterLists> lists;
  return lists.get();
}

CluFilterLists::CluFilterLists() {
  base::FilePath user_data;
  if (base::PathService::Get(chrome::DIR_USER_DATA, &user_data)) {
    dir_ = user_data.Append(kDirName);
  }
  if (CluAppSettings* settings = CluAppSettings::Get()) {
    // Neither ever goes.
    settings->AddObserver(this);
    entries_ = ReadFilterLists(settings->GetValue(kBlockingListsKey));
  }
  if (entries_.empty()) {
    // Nothing to read, so no page waits. A folder left by lists since removed goes with the next change.
    loaded_ = true;
  } else {
    Load();
  }
  timer_.Start(FROM_HERE, kCheckEvery,
               base::BindRepeating(&CluFilterLists::Fetch,
                                   base::Unretained(this), /*all=*/false));
}

CluFilterLists::~CluFilterLists() = default;

base::CallbackListSubscription CluFilterLists::AddCallback(
    base::RepeatingClosure callback) {
  return callbacks_.Add(std::move(callback));
}

std::vector<CluFilterLists::Status> CluFilterLists::List() const {
  std::vector<Status> out;
  for (const FilterListEntry& entry : entries_) {
    Status status{.url = entry.url};
    if (const auto it = sources_.find(entry.url); it != sources_.end()) {
      status.loading = !!it->second.loader;
      status.failed = it->second.failed;
      status.filters = it->second.filters;
      status.updated = it->second.updated;
    }
    out.push_back(std::move(status));
  }
  return out;
}

void CluFilterLists::Refresh() {
  Fetch(/*all=*/true);
}

void CluFilterLists::OnAppSettingsChanged() {
  CluAppSettings* settings = CluAppSettings::Get();
  std::vector<FilterListEntry> entries =
      settings ? ReadFilterLists(settings->GetValue(kBlockingListsKey))
               : std::vector<FilterListEntry>();
  if (entries == entries_) {
    return;
  }
  entries_ = std::move(entries);
  // A removed list's loader goes with it.
  std::erase_if(sources_, [this](const auto& source) {
    return !std::ranges::contains(entries_, source.first,
                                  &FilterListEntry::url);
  });
  Load();
}

// static
CluFilterLists::Loaded CluFilterLists::LoadFrom(
    const base::FilePath& dir,
    std::vector<FilterListEntry> entries) {
  Loaded out;
  std::set<base::FilePath> keep;
  std::vector<std::string> texts;
  std::vector<std::string> urls;
  for (const FilterListEntry& entry : entries) {
    const base::FilePath path = dir.AppendASCII(FileNameFor(entry.url));
    keep.insert(path);
    base::File::Info info;
    if (!base::GetFileInfo(path, &info)) {
      continue;
    }
    out.copies[entry.url].updated = info.last_modified;
    std::string text;
    if (entry.on &&
        base::ReadFileToStringWithMaxSize(path, &text, kMaxListBytes)) {
      texts.push_back(std::move(text));
      urls.push_back(entry.url);
    }
  }
  base::FileEnumerator files(dir, /*recursive=*/false,
                             base::FileEnumerator::FILES,
                             FILE_PATH_LITERAL("*.txt"));
  for (base::FilePath file = files.Next(); !file.empty(); file = files.Next()) {
    if (!keep.contains(file)) {
      base::DeleteFile(file);
    }
  }
  if (texts.empty()) {
    return out;
  }
  out.compiled = CompileFilterLists(texts);
  std::string digests;
  for (size_t i = 0; i < texts.size(); ++i) {
    out.copies[urls[i]].filters = out.compiled.used[i];
    digests += base::SHA1HashString(texts[i]);
  }
  out.version =
      base::ToLowerASCII(base::HexEncode(base::SHA1HashString(digests)))
          .substr(0, 16);
  return out;
}

void CluFilterLists::Load() {
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_BLOCKING},
      base::BindOnce(&CluFilterLists::LoadFrom, dir_, entries_),
      base::BindOnce(&CluFilterLists::OnLoaded, weak_ptr_factory_.GetWeakPtr(),
                     ++generation_));
}

void CluFilterLists::OnLoaded(int generation, Loaded loaded) {
  if (generation != generation_) {
    return;
  }
  for (const FilterListEntry& entry : entries_) {
    Source& source = sources_[entry.url];
    const auto copy = loaded.copies.find(entry.url);
    const bool has = copy != loaded.copies.end();
    source.filters = has ? copy->second.filters : 0;
    source.updated = has ? copy->second.updated : base::Time();
    if (has && entry.on) {
      source.failed = source.filters == 0;
    }
  }
  const bool changed = !loaded_ || loaded.version != version_;
  loaded_ = true;
  compiled_ = std::move(loaded.compiled);
  version_ = std::move(loaded.version);
  if (changed) {
    callbacks_.Notify();
  }
  Fetch(/*all=*/false);
}

void CluFilterLists::Fetch(bool all) {
  SystemNetworkContextManager* network =
      g_browser_process ? g_browser_process->system_network_context_manager()
                        : nullptr;
  if (!network || dir_.empty()) {
    return;
  }
  for (const FilterListEntry& entry : entries_) {
    Source& source = sources_[entry.url];
    if (!entry.on || source.loader) {
      continue;
    }
    // A try that failed waits for the timer or for Refresh(): Load() comes here after every change.
    const bool due = source.updated.is_null()
                         ? !source.failed
                         : base::Time::Now() - source.updated > kMaxAge;
    if (!all && !due) {
      continue;
    }
    auto request = std::make_unique<network::ResourceRequest>();
    request->url = GURL(entry.url);
    request->method = "GET";
    request->credentials_mode = network::mojom::CredentialsMode::kOmit;
    source.loader = network::SimpleURLLoader::Create(std::move(request),
                                                     kTrafficAnnotation);
    source.loader->SetTimeoutDuration(kFetchTimeout);
    // The loader goes with the source, and its callback with it. To a file: a string may hold 5 MB at most.
    source.loader->DownloadToTempFile(
        network->GetSharedURLLoaderFactory().get(),
        base::BindOnce(&CluFilterLists::OnFetched, base::Unretained(this),
                       entry.url),
        kMaxListBytes);
  }
}

void CluFilterLists::OnFetched(std::string url, base::FilePath fetched) {
  const auto it = sources_.find(url);
  // A redirect may not leave https.
  const bool safe =
      it != sources_.end() &&
      IsFilterListUrl(it->second.loader->GetFinalURL().spec());
  if (it != sources_.end()) {
    it->second.loader.reset();
    it->second.failed = !safe || fetched.empty();
  }
  if (!safe || fetched.empty()) {
    if (!fetched.empty()) {
      base::ThreadPool::PostTask(
          FROM_HERE,
          {base::MayBlock(), base::TaskShutdownBehavior::BLOCK_SHUTDOWN},
          base::GetDeleteFileCallback(fetched));
    }
    return;
  }
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE,
      {base::MayBlock(), base::TaskPriority::USER_VISIBLE,
       base::TaskShutdownBehavior::SKIP_ON_SHUTDOWN},
      base::BindOnce(&Save, dir_.AppendASCII(FileNameFor(url)),
                     std::move(fetched)),
      base::BindOnce(&CluFilterLists::OnSaved, weak_ptr_factory_.GetWeakPtr(),
                     url));
}

void CluFilterLists::OnSaved(std::string url, bool saved) {
  const auto it = sources_.find(url);
  if (!saved && it != sources_.end()) {
    it->second.failed = true;
    return;
  }
  // The lists still on their way load the rest when they come.
  Load();
}

}  // namespace clu
