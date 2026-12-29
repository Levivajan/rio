// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/webui/clu_icon_backfill.h"

#include <algorithm>
#include <utility>

#include "base/containers/flat_map.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/no_destructor.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/time/time.h"
#include "chrome/browser/favicon/favicon_service_factory.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "clu/browser/ui/webui/clu_url_policy.h"
#include "components/favicon/core/favicon_service.h"
#include "components/favicon_base/favicon_types.h"
#include "components/history/core/browser/history_service.h"
#include "components/keyed_service/core/service_access_type.h"
#include "content/public/browser/storage_partition.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "services/data_decoder/public/cpp/decode_image.h"
#include "services/data_decoder/public/mojom/image_decoder.mojom.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "services/network/public/mojom/fetch_api.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/color_analysis.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/image/image.h"
#include "url/url_constants.h"

namespace clu {

namespace {

constexpr char kVersion[] = "f";
// The page's HTML is read only for its head; more than this is not needed.
constexpr size_t kMaxPageBytes = 512 * 1024;
// An icon file bigger than this is not an icon.
constexpr size_t kMaxIconBytes = 256 * 1024;
// A decoded icon is shrunk to fit this (256 x 256 RGBA).
constexpr uint64_t kMaxDecodedBytes = 256 * 256 * 4;
// Declared icons tried before /favicon.ico.
constexpr size_t kMaxDeclaredTries = 3;
constexpr base::TimeDelta kFetchTimeout = base::Seconds(15);

constexpr net::NetworkTrafficAnnotationTag kTrafficAnnotation =
    net::DefineNetworkTrafficAnnotation("rio_icon_backfill", R"(
        semantics {
          sender: "Rio sidebar icons"
          description:
            "Reads the HTML of a favorite, pinned or Today tab the user has "
            "not opened in this profile yet, for the icons it declares, and "
            "fetches the best of them or the site's /favicon.ico, so the "
            "sidebar shows the site's icon instead of a globe. No script runs "
            "and nothing is rendered."
          trigger:
            "A window shows a tab without a page whose site has no icon in the "
            "browser's favicon database. Once per site per launch."
          data: "None. No cookies or credentials are sent."
          destination: WEBSITE
        }
        policy {
          cookies_allowed: NO
          setting: "Remove the tab."
          policy_exception_justification: "Not implemented."
        })");

std::unique_ptr<network::SimpleURLLoader> MakeLoader(const GURL& url) {
  auto request = std::make_unique<network::ResourceRequest>();
  request->url = url;
  request->credentials_mode = network::mojom::CredentialsMode::kOmit;
  std::unique_ptr<network::SimpleURLLoader> loader =
      network::SimpleURLLoader::Create(std::move(request), kTrafficAnnotation);
  loader->SetTimeoutDuration(kFetchTimeout);
  return loader;
}

base::flat_map<std::string, std::string>& IconColors() {
  static base::NoDestructor<base::flat_map<std::string, std::string>> colors;
  return *colors;
}

}  // namespace

std::optional<std::string> IconColor(const GURL& icon_url,
                                     const SkBitmap& bitmap) {
  if (std::optional<std::string> cached = CachedIconColor(icon_url)) {
    return cached;
  }
  if (bitmap.drawsNothing()) {
    return std::nullopt;
  }
  const SkColor color = color_utils::CalculateKMeanColorOfBitmap(bitmap);
  std::string hex = base::StringPrintf("#%02x%02x%02x", SkColorGetR(color),
                                       SkColorGetG(color), SkColorGetB(color));
  // A small cache: a long session starts over rather than growing without bound.
  if (IconColors().size() >= 256) {
    IconColors().clear();
  }
  IconColors().insert_or_assign(icon_url.spec(), hex);
  return hex;
}

std::optional<std::string> CachedIconColor(const GURL& icon_url) {
  const auto it = IconColors().find(icon_url.spec());
  return it != IconColors().end() ? std::optional<std::string>(it->second)
                                  : std::nullopt;
}

GURL DatedIconUrl(const GURL& page_url, const GURL& icon_url, int day) {
  if (day < 1 || day > 31 || !page_url.SchemeIs(url::kHttpsScheme) ||
      page_url.host() != "calendar.google.com" ||
      !icon_url.SchemeIs(url::kHttpsScheme) || !icon_url.has_host() ||
      !(icon_url.host() == "google.com" ||
        icon_url.host().ends_with(".google.com") ||
        icon_url.host() == "gstatic.com" ||
        icon_url.host().ends_with(".gstatic.com"))) {
    return GURL();
  }
  // The last path segment: "<name>_<day>.ico" or ".png", the day one or two digits.
  const std::string_view path = icon_url.path();
  const size_t slash = path.rfind('/');
  const std::string_view file = path.substr(slash + 1);
  const size_t dot = file.rfind('.');
  const size_t under = file.rfind('_', dot);
  if (dot == std::string_view::npos || under == std::string_view::npos ||
      under + 1 >= dot || dot - under - 1 > 2) {
    return GURL();
  }
  const std::string_view ext = file.substr(dot);
  const std::string_view digits = file.substr(under + 1, dot - under - 1);
  if ((ext != ".ico" && ext != ".png") ||
      !std::ranges::all_of(digits, base::IsAsciiDigit<char>)) {
    return GURL();
  }
  const std::string today =
      digits.size() == 2 && digits[0] == '0' && day < 10
          ? base::StrCat({"0", base::NumberToString(day)})
          : base::NumberToString(day);
  if (digits == today) {
    return GURL();
  }
  GURL::Replacements replacements;
  const std::string new_path =
      base::StrCat({path.substr(0, slash + 1 + under + 1), today, ext});
  replacements.SetPathStr(new_path);
  replacements.ClearQuery();
  replacements.ClearRef();
  return icon_url.ReplaceComponents(replacements);
}

std::string IconBackfillKey(const GURL& page_url) {
  // Each Calendar account's page keeps its own icon mapping, so each gets its own dated swap.
  if (page_url.SchemeIs(url::kHttpsScheme) &&
      page_url.host() == "calendar.google.com") {
    return page_url.GetWithoutRef().spec();
  }
  return url::Origin::Create(page_url).Serialize();
}

struct CluIconBackfill::Job {
  GURL page_url;
  url::Origin origin;
  std::string key;
  std::vector<GURL> icon_urls;
  size_t next = 0;
  std::unique_ptr<network::SimpleURLLoader> loader;
  // A dated icon (DatedIconUrl()): fetched directly and stored over the page's other day's icon.
  bool dated = false;
};

CluIconBackfill::CluIconBackfill(Profile* profile,
                                 base::RepeatingClosure on_icon)
    : profile_(profile), on_icon_(std::move(on_icon)) {
  // A private window reads no database, so it has no miss to read again.
  history::HistoryService* history =
      profile_ && !profile_->IsOffTheRecord()
          ? HistoryServiceFactory::GetForProfile(
                profile_, ServiceAccessType::EXPLICIT_ACCESS)
          : nullptr;
  if (history) {
    favicons_changed_ = history->AddFaviconsChangedCallback(
        base::BindRepeating(&CluIconBackfill::OnFaviconsChanged,
                            base::Unretained(this)));
  }
}

CluIconBackfill::~CluIconBackfill() = default;

std::string_view CluIconBackfill::Version(const GURL& page_url) {
  if (!IsWebUrl(page_url) || !profile_ || profile_->IsOffTheRecord()) {
    return std::string_view();
  }
  const std::string key = IconBackfillKey(page_url);
  if (auto it = origins_.find(key); it != origins_.end()) {
    const auto version = versions_.find(key);
    return it->second == State::kStored && version != versions_.end()
               ? std::string_view(version->second)
               : std::string_view();
  }
  favicon::FaviconService* favicons = FaviconServiceFactory::GetForProfile(
      profile_, ServiceAccessType::EXPLICIT_ACCESS);
  if (!favicons || origins_.size() >= kMaxOrigins) {
    return std::string_view();
  }
  origins_.emplace(key, State::kChecking);
  // As favicon2 asks: any icon of the host will do.
  favicons->GetRawFaviconForPageURL(
      page_url, {favicon_base::IconType::kFavicon}, /*desired_size_in_pixel=*/0,
      /*fallback_to_host=*/true,
      base::BindOnce(&CluIconBackfill::OnLookup, weak_factory_.GetWeakPtr(),
                     page_url),
      &tracker_);
  return std::string_view();
}

std::optional<std::string> CluIconBackfill::Color(const GURL& page_url) {
  if (!IsWebUrl(page_url)) {
    return std::nullopt;
  }
  const std::string key = PageColorKey(page_url);
  if (std::optional<std::string> color = colors_.Find(key)) {
    return color;
  }
  // A private window keeps its live colors in memory only and never reads the profile's database.
  if (!profile_ || profile_->IsOffTheRecord()) {
    return std::nullopt;
  }
  favicon::FaviconService* favicons = FaviconServiceFactory::GetForProfile(
      profile_, ServiceAccessType::EXPLICIT_ACCESS);
  if (!favicons || !colors_.StartLookup(key)) {
    return std::nullopt;
  }
  // The page's own icon, else its host's, as favicon2 shows the row.
  favicons->GetRawFaviconForPageURL(
      page_url, {favicon_base::IconType::kFavicon}, /*desired_size_in_pixel=*/0,
      /*fallback_to_host=*/true,
      base::BindOnce(&CluIconBackfill::OnColorLookup,
                     weak_factory_.GetWeakPtr(), key),
      &tracker_);
  return std::nullopt;
}

std::optional<std::string> CluIconBackfill::AsleepColor(const GURL& page_url) {
  if (std::optional<std::string> color = Color(page_url)) {
    return color;
  }
  // bt1477 #13: the database has no icon for the page or its host: the color of another page on its origin, as the
  // host fallback gives where it can (never for a site on a port). Only once the read is done, so a page whose own
  // icon is on its way never flashes its neighbor's color.
  if (!IsWebUrl(page_url) || !colors_.Missed(PageColorKey(page_url))) {
    return std::nullopt;
  }
  return colors_.FindOnOrigin(url::Origin::Create(page_url));
}

void CluIconBackfill::KeepColor(const GURL& page_url,
                                const std::string& color) {
  if (!IsWebUrl(page_url)) {
    return;
  }
  if (colors_.Keep(PageColorKey(page_url), color)) {
    colors_.ForgetMisses(url::Origin::Create(page_url));
  }
}

void CluIconBackfill::OnColorLookup(
    const std::string& key,
    const favicon_base::FaviconRawBitmapResult& result) {
  std::optional<std::string> color;
  if (result.is_valid()) {
    // The database's bytes are PNG the browser wrote itself (favicon2 decodes them the same way).
    color = CachedIconColor(result.icon_url);
    if (!color) {
      color = IconColor(result.icon_url,
                        gfx::PNGCodec::Decode(
                            base::span<const uint8_t>(*result.bitmap_data)));
    }
  }
  const bool found = colors_.OnLookup(key, color);
  // A miss lets an asleep row take another page's color on its origin (AsleepColor()), so the rows ask again then too.
  if (on_icon_ && (found || (!color && colors_.FindOnOrigin(url::Origin::Create(GURL(key)))))) {
    on_icon_.Run();
  }
}

void CluIconBackfill::OnFaviconsChanged(const std::set<GURL>& page_urls,
                                        const GURL& icon_url) {
  bool changed = false;
  for (const GURL& page_url : page_urls) {
    if (!IsWebUrl(page_url)) {
      continue;
    }
    changed |= colors_.ForgetMisses(url::Origin::Create(page_url));
    const std::string key = IconBackfillKey(page_url);
    const auto it = origins_.find(key);
    if (it != origins_.end() && (it->second == State::kFetching || it->second == State::kFailed)) {
      changed |= versions_.try_emplace(key, kVersion).second;
      it->second = State::kStored;
    }
  }
  if (changed && on_icon_) {
    on_icon_.Run();
  }
}

void CluIconBackfill::OnLookup(
    const GURL& page_url,
    const favicon_base::FaviconRawBitmapResult& result) {
  const std::string key = IconBackfillKey(page_url);
  if (result.is_valid()) {
    base::Time::Exploded now;
    base::Time::Now().LocalExplode(&now);
    const GURL dated =
        DatedIconUrl(page_url, result.icon_url, now.day_of_month);
    if (dated.is_valid()) {
      FetchDated(page_url, dated);
      return;
    }
    origins_[key] = State::kDone;
    return;
  }
  origins_[key] = State::kFetching;
  queue_.push_back(page_url);
  Pump();
}

std::string_view CluIconBackfill::DatedVersion(const GURL& page_url,
                                               const GURL& icon_url) {
  if (!IsWebUrl(page_url) || !profile_ || profile_->IsOffTheRecord()) {
    return std::string_view();
  }
  const std::string key = IconBackfillKey(page_url);
  if (auto it = origins_.find(key); it != origins_.end()) {
    const auto version = versions_.find(key);
    return it->second == State::kStored && version != versions_.end()
               ? std::string_view(version->second)
               : std::string_view();
  }
  base::Time::Exploded now;
  base::Time::Now().LocalExplode(&now);
  const GURL dated = DatedIconUrl(page_url, icon_url, now.day_of_month);
  if (!dated.is_valid() || origins_.size() >= kMaxOrigins) {
    return std::string_view();
  }
  FetchDated(page_url, dated);
  return std::string_view();
}

void CluIconBackfill::FetchDated(const GURL& page_url, const GURL& dated) {
  const std::string key = IconBackfillKey(page_url);
  origins_[key] = State::kFetching;
  auto job = std::make_unique<Job>();
  job->page_url = page_url;
  job->origin = url::Origin::Create(page_url);
  job->key = key;
  job->icon_urls.push_back(dated);
  job->dated = true;
  Job* raw = job.get();
  jobs_.push_back(std::move(job));
  TryNextIcon(raw);
}

void CluIconBackfill::Pump() {
  while (jobs_.size() < kMaxActive && !queue_.empty()) {
    auto job = std::make_unique<Job>();
    job->page_url = std::move(queue_.front());
    queue_.pop_front();
    job->origin = url::Origin::Create(job->page_url);
    job->key = IconBackfillKey(job->page_url);
    job->loader = MakeLoader(job->page_url);
    Job* raw = job.get();
    jobs_.push_back(std::move(job));
    scoped_refptr<network::SharedURLLoaderFactory> factory =
        profile_->GetDefaultStoragePartition()
            ->GetURLLoaderFactoryForBrowserProcess();
    raw->loader->DownloadToString(
        factory.get(),
        base::BindOnce(&CluIconBackfill::OnPage, weak_factory_.GetWeakPtr(),
                       raw),
        kMaxPageBytes);
  }
}

void CluIconBackfill::OnPage(Job* job, std::optional<std::string> body) {
  const network::mojom::URLResponseHead* head = job->loader->ResponseInfo();
  if (body && head && head->mime_type == "text/html") {
    job->icon_urls = DeclaredIconUrls(*body, job->loader->GetFinalURL());
    if (job->icon_urls.size() > kMaxDeclaredTries) {
      job->icon_urls.resize(kMaxDeclaredTries);
    }
  }
  const GURL favicon_ico = job->origin.GetURL().Resolve("/favicon.ico");
  if (std::find(job->icon_urls.begin(), job->icon_urls.end(), favicon_ico) ==
      job->icon_urls.end()) {
    job->icon_urls.push_back(favicon_ico);
  }
  TryNextIcon(job);
}

void CluIconBackfill::TryNextIcon(Job* job) {
  if (job->next >= job->icon_urls.size()) {
    Finish(job, /*stored=*/false);
    return;
  }
  const GURL icon_url = job->icon_urls[job->next++];
  job->loader = MakeLoader(icon_url);
  scoped_refptr<network::SharedURLLoaderFactory> factory =
      profile_->GetDefaultStoragePartition()
          ->GetURLLoaderFactoryForBrowserProcess();
  job->loader->DownloadToString(
      factory.get(),
      base::BindOnce(&CluIconBackfill::OnIconBytes, weak_factory_.GetWeakPtr(),
                     job, icon_url),
      kMaxIconBytes);
}

void CluIconBackfill::OnIconBytes(Job* job,
                                  const GURL& icon_url,
                                  std::optional<std::string> body) {
  job->loader.reset();
  if (!body || body->empty()) {
    TryNextIcon(job);
    return;
  }
  // A .ico holds several sizes: the one nearest the 16 pt slot at 2x.
  data_decoder::DecodeImageIsolated(
      base::as_byte_span(*body), data_decoder::mojom::ImageCodec::kDefault,
      /*shrink_to_fit=*/true, kMaxDecodedBytes, gfx::Size(32, 32),
      base::BindOnce(&CluIconBackfill::OnDecoded, weak_factory_.GetWeakPtr(),
                     job, icon_url));
}

void CluIconBackfill::OnDecoded(Job* job,
                                const GURL& icon_url,
                                const SkBitmap& bitmap) {
  favicon::FaviconService* favicons = FaviconServiceFactory::GetForProfile(
      profile_, ServiceAccessType::EXPLICIT_ACCESS);
  if (!favicons) {
    Finish(job, /*stored=*/false);
    return;
  }
  if (bitmap.drawsNothing()) {
    TryNextIcon(job);
    return;
  }
  // The icon is stored for the job's page only; other pages on the site read it from the database (Finish()).
  if (std::optional<std::string> color = IconColor(icon_url, bitmap)) {
    colors_.Keep(PageColorKey(job->page_url), *color);
  }
  if (job->dated) {
    // Today's icon replaces the other day's mapping for the row's page (SetOnDemandFavicons never overwrites one).
    favicons->SetFavicons({job->page_url}, icon_url,
                          favicon_base::IconType::kFavicon,
                          gfx::Image::CreateFrom1xBitmap(bitmap));
    base::Time::Exploded now;
    base::Time::Now().LocalExplode(&now);
    versions_[job->key] =
        base::StrCat({"d", base::NumberToString(now.day_of_month)});
    Finish(job, /*stored=*/true);
    return;
  }
  favicons->SetOnDemandFavicons(
      job->page_url, icon_url, favicon_base::IconType::kFavicon,
      gfx::Image::CreateFrom1xBitmap(bitmap),
      base::BindOnce(&CluIconBackfill::Finish, weak_factory_.GetWeakPtr(),
                     job));
}

void CluIconBackfill::Finish(Job* job, bool stored) {
  // An icon that arrived another way while this looked counts too (OnFaviconsChanged()).
  origins_[job->key] = stored || versions_.contains(job->key) ? State::kStored
                       : job->dated                           ? State::kDone
                                                              : State::kFailed;
  if (stored) {
    versions_.try_emplace(job->key, kVersion);
    // favicon2 now shows the stored icon for the site's other rows too (it falls back to the host), so their rings
    // read it.
    colors_.ForgetMisses(job->origin);
  }
  std::erase_if(jobs_, [job](const std::unique_ptr<Job>& j) {
    return j.get() == job;
  });
  Pump();
  if (stored && on_icon_) {
    on_icon_.Run();
  }
}

}  // namespace clu
