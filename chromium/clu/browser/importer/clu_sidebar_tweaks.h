// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_IMPORTER_CLU_SIDEBAR_TWEAKS_H_
#define CLU_BROWSER_IMPORTER_CLU_SIDEBAR_TWEAKS_H_

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "clu/browser/site/clu_tweak_rules.h"

// The changes the sidebar file's browser keeps for sites, as Site tweaks. It has them in the cache of its account's
// document store, a LevelDB with one document per change: the site, whether it is on, and JSON with the CSS, the
// JavaScript, the hidden elements, the font, the text size and the colors. Only a copy under `temp_root` is opened.
// Blocking.
//
// A hue the page is painted with has no control in Rio, so it stays behind; the rest of the colors come over as
// brightness, contrast and invert. A tweak with JavaScript comes switched off, so an import never runs code on a page.
namespace clu {

// The newest first, one per site: one that is on wins over one that is off. Each has something in it.
std::vector<SiteTweak> ReadSidebarTweaks(const base::FilePath& root, const base::FilePath& temp_root);

// The string fields of one cached document (protobuf). Junk reads as none.
std::map<std::string, std::string> DocumentStrings(base::span<const uint8_t> document);
// nullopt when the fields name no site, or change nothing Rio can.
std::optional<SiteTweak> TweakFromFields(const std::map<std::string, std::string>& fields);

}  // namespace clu

#endif  // CLU_BROWSER_IMPORTER_CLU_SIDEBAR_TWEAKS_H_
