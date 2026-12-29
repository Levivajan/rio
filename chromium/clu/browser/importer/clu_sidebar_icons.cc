// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/importer/clu_sidebar_icons.h"

#include <cstdint>
#include <memory>
#include <set>
#include <utility>

#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/task/thread_pool.h"
#include "chrome/browser/favicon/favicon_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "clu/browser/importer/clu_sidebar_icon_file.h"
#include "components/favicon/core/favicon_service.h"
#include "components/favicon_base/favicon_types.h"
#include "components/keyed_service/core/service_access_type.h"
#include "services/data_decoder/public/cpp/decode_image.h"
#include "services/data_decoder/public/mojom/image_decoder.mojom.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/image/image.h"
#include "url/gurl.h"

namespace clu {

namespace {

// A decoded icon is shrunk to fit this (256 x 256 RGBA).
constexpr uint64_t kMaxDecodedBytes = 256 * 256 * 4;

// The icon's own address in the database: the site's /favicon.ico with the image's name as its fragment, so pages of
// one site with different icons keep them and pages with the same one share it.
GURL IconUrl(const GURL& page_url, const std::string& name) {
  GURL::Replacements replacements;
  replacements.SetPathStr("/favicon.ico");
  replacements.ClearQuery();
  replacements.SetRefStr(name);
  replacements.ClearUsername();
  replacements.ClearPassword();
  return page_url.ReplaceComponents(replacements);
}

}  // namespace

struct CluSidebarIcons::Job {
  base::WeakPtr<Profile> profile;
  base::FilePath root;
  std::string key;
  GURL page_url;
};

CluSidebarIcons::CluSidebarIcons() = default;
CluSidebarIcons::~CluSidebarIcons() = default;

void CluSidebarIcons::Add(base::WeakPtr<Profile> profile, const base::FilePath& root, std::vector<Item> items) {
  const bool idle = jobs_.empty();
  std::set<GURL> seen;
  for (Item& item : items) {
    GURL page_url(item.url);
    if (seen.size() >= kMaxIcons) {
      break;
    }
    if (page_url.SchemeIsHTTPOrHTTPS() && seen.insert(page_url).second) {
      jobs_.push_back(std::make_unique<Job>(Job{
          .profile = profile, .root = root, .key = std::move(item.key), .page_url = std::move(page_url)}));
    }
  }
  if (idle) {
    Next();
  }
}

void CluSidebarIcons::Next() {
  // A profile deleted since then takes its icons with it.
  while (!jobs_.empty() && !jobs_.front()->profile) {
    jobs_.pop_front();
  }
  if (jobs_.empty()) {
    return;
  }
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE,
      {base::MayBlock(), base::TaskPriority::BEST_EFFORT, base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN},
      base::BindOnce(&ReadSidebarIcon, jobs_.front()->root, jobs_.front()->key),
      base::BindOnce(&CluSidebarIcons::OnRead, weak_factory_.GetWeakPtr()));
}

void CluSidebarIcons::OnRead(std::string bytes) {
  if (bytes.empty()) {
    jobs_.pop_front();
    Next();
    return;
  }
  data_decoder::DecodeImage(&decoder_, base::as_byte_span(bytes), data_decoder::mojom::ImageCodec::kDefault,
                            /*shrink_to_fit=*/true, kMaxDecodedBytes, gfx::Size(32, 32),
                            base::BindOnce(&CluSidebarIcons::OnDecoded, weak_factory_.GetWeakPtr(), Md5Name(bytes)));
}

void CluSidebarIcons::OnDecoded(const std::string& name, const SkBitmap& bitmap) {
  const std::unique_ptr<Job> job = std::move(jobs_.front());
  jobs_.pop_front();
  favicon::FaviconService* favicons =
      job->profile ? FaviconServiceFactory::GetForProfile(job->profile.get(), ServiceAccessType::EXPLICIT_ACCESS)
                   : nullptr;
  if (favicons && !bitmap.drawsNothing()) {
    favicons->SetOnDemandFavicons(job->page_url, IconUrl(job->page_url, name), favicon_base::IconType::kFavicon,
                                  gfx::Image::CreateFrom1xBitmap(bitmap), base::DoNothing());
  }
  Next();
}

}  // namespace clu
