// Copyright 2026 The Rio Authors. All rights reserved.

#include <memory>
#include <string>
#include <vector>

#include "clu/browser/system/clu_system_hooks.h"
#include "clu/browser/system/clu_system_service.h"

// Rio ships on macOS only; elsewhere the system parts do nothing, so the tree still builds there.
namespace clu::system {

namespace {

class OtherPlatform : public CluSystemService::Platform {
 public:
  void IndexSpotlight(const std::vector<SpotlightItem>&, const std::vector<std::string>&) override {}
  void ReplaceSpotlight(const std::vector<SpotlightItem>&) override {}
  void ClearSpotlight() override {}
  void SetMenuBarExtra(bool) override {}
  void SetServicesProvider(bool) override {}
  std::string AppleEventSender() override { return std::string(); }
  void ActivateApp() override {}
  void ReadFocusFilter() override {}
  void UpdateShortcutParameters() override {}
};

}  // namespace

std::unique_ptr<CluSystemService::Platform> CreatePlatform() {
  return std::make_unique<OtherPlatform>();
}

}  // namespace clu::system

namespace clu {

void StartSystemIntegration() {
  system::CluSystemService::Get()->Start();
}

bool WillContinueSpotlightActivity(const std::string&) {
  return false;
}

bool OpenUrlsDroppedOnDock(const std::vector<GURL>& urls) {
  return system::CluSystemService::Get()->OpenUrlsDroppedOnDock(urls);
}

}  // namespace clu
