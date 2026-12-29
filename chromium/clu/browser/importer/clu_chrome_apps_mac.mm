// Copyright 2026 The Rio Authors. All rights reserved.

#import <AppKit/AppKit.h>

#include "base/strings/sys_string_conversions.h"
#include "clu/browser/importer/clu_import_detect.h"

namespace clu {

std::vector<ChromeChannel> InstalledChromeApps() {
  std::vector<ChromeChannel> installed;
  @autoreleasepool {
    for (const ChromeChannelInfo& c : ChromeChannels()) {
      if ([NSWorkspace.sharedWorkspace
              URLForApplicationWithBundleIdentifier:base::SysUTF8ToNSString(c.bundle_id)]) {
        installed.push_back(c.channel);
      }
    }
  }
  return installed;
}

}  // namespace clu
