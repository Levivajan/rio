// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/site/clu_dev_mode.h"

#include <map>
#include <memory>
#include <optional>
#include <utility>

#include "base/check.h"
#include "base/functional/callback.h"
#include "base/supports_user_data.h"
#include "base/values.h"
#include "clu/browser/site/clu_site_key.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"

namespace clu {

namespace {

const char kPrivateSitesKey[] = "clu_private_dev_mode_sites";

// What the private windows of one profile chose.
struct PrivateSites : public base::SupportsUserData::Data {
  static PrivateSites* Find(base::SupportsUserData* profile) {
    return static_cast<PrivateSites*>(profile->GetUserData(kPrivateSitesKey));
  }
  static PrivateSites& Ensure(base::SupportsUserData* profile) {
    if (!Find(profile)) {
      profile->SetUserData(kPrivateSitesKey, std::make_unique<PrivateSites>());
    }
    return *Find(profile);
  }

  // Site to choice, by the pref a regular window keeps the same choice in.
  std::map<std::string, std::map<std::string, bool>> choices;
  base::RepeatingClosureList changed;
};

std::optional<bool> Choice(PrefService* local_state,
                           base::SupportsUserData* private_profile,
                           const char* pref,
                           const std::string& site) {
  if (private_profile) {
    if (PrivateSites* sites = PrivateSites::Find(private_profile)) {
      const std::map<std::string, bool>& own = sites->choices[pref];
      if (auto it = own.find(site); it != own.end()) {
        return it->second;
      }
    }
  }
  return local_state ? local_state->GetDict(pref).FindBool(site) : std::nullopt;
}

void SetChoice(PrefService* local_state,
               base::SupportsUserData* private_profile,
               const char* pref,
               const std::string& site,
               bool on,
               bool default_on) {
  if (!IsSiteKey(site)) {
    return;
  }
  if (private_profile) {
    PrivateSites& sites = PrivateSites::Ensure(private_profile);
    sites.choices[pref][site] = on;
    sites.changed.Notify();
    return;
  }
  if (!local_state) {
    return;
  }
  ScopedDictPrefUpdate update(local_state, pref);
  // The default needs no row, so the dictionary holds only real choices.
  if (on == default_on) {
    update->Remove(site);
  } else {
    update->Set(site, on);
  }
}

}  // namespace

bool IsSiteInDevMode(PrefService* local_state,
                     base::SupportsUserData* private_profile,
                     const std::string& site) {
  return Choice(local_state, private_profile, kCluDevModeSitesPref, site)
      .value_or(DevModeDefault(site));
}

void SetSiteDevMode(PrefService* local_state,
                    base::SupportsUserData* private_profile,
                    const std::string& site,
                    bool on) {
  SetChoice(local_state, private_profile, kCluDevModeSitesPref, site, on,
            DevModeDefault(site));
}

bool IsSiteReloadedWithoutCache(PrefService* local_state,
                                base::SupportsUserData* private_profile,
                                const std::string& site) {
  return Choice(local_state, private_profile, kCluNoCacheSitesPref, site)
      .value_or(false);
}

void SetSiteReloadedWithoutCache(PrefService* local_state,
                                 base::SupportsUserData* private_profile,
                                 const std::string& site,
                                 bool on) {
  SetChoice(local_state, private_profile, kCluNoCacheSitesPref, site, on,
            /*default_on=*/false);
}

base::CallbackListSubscription ObservePrivateDevMode(
    base::SupportsUserData* private_profile,
    base::RepeatingClosure callback) {
  CHECK(private_profile);
  return PrivateSites::Ensure(private_profile).changed.Add(std::move(callback));
}

}  // namespace clu
