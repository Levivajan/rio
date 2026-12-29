// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_SYSTEM_CLU_SYSTEM_HOOKS_H_
#define CLU_BROWSER_SYSTEM_CLU_SYSTEM_HOOKS_H_

#include <string>
#include <vector>

class GURL;

#if defined(__OBJC__)
@class NSUserActivity;
#endif

// The one-line hooks the app controller patch calls for the macOS features. This header
// has its own GN target with no dependencies; the implementations live in //clu/browser/system. Each does nothing,
// and answers false, while its beta switch is off.
namespace clu {

// -applicationDidFinishLaunching:: starts the Spotlight index, the menu bar extra, the Services provider and the
// Shortcuts handler for the switches that are on, and follows the switches from then on.
void StartSystemIntegration();

#if defined(__OBJC__)
// -application:continueUserActivity:: a Spotlight result Rio indexed (CSSearchableItemActionType with the item's
// identifier) opens in its space. True when Rio took it. -application:willContinueUserActivityWithType: asks
// WillContinueSpotlightActivity() first.
bool ContinueSpotlightActivity(NSUserActivity* activity);
#endif
bool WillContinueSpotlightActivity(const std::string& activity_type);

// openStartupTabsReplacingNTP: links dropped on the Dock icon open as tabs in the current space instead of Mini
// windows (beta.shareToRio). True when Rio took every URL.
bool OpenUrlsDroppedOnDock(const std::vector<GURL>& urls);

}  // namespace clu

#endif  // CLU_BROWSER_SYSTEM_CLU_SYSTEM_HOOKS_H_
