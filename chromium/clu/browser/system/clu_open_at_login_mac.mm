// Copyright 2026 The Rio Authors. All rights reserved.

#import <ServiceManagement/ServiceManagement.h>

#include "base/apple/foundation_util.h"
#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/strings/sys_string_conversions.h"
#include "clu/browser/system/clu_open_at_login.h"
#include "content/public/common/content_switches.h"

namespace clu {

namespace {

// A test never reads or changes this Mac's login items.
bool HasLoginItem() {
  return base::apple::AmIBundled() &&
         !base::CommandLine::ForCurrentProcess()->HasSwitch(switches::kTestType);
}

OpenAtLoginState Read() {
  @autoreleasepool {
    if (!HasLoginItem()) {
      return OpenAtLoginState::kUnavailable;
    }
    switch (SMAppService.mainAppService.status) {
      case SMAppServiceStatusEnabled:
        return OpenAtLoginState::kOn;
      case SMAppServiceStatusRequiresApproval:
        return OpenAtLoginState::kNeedsApproval;
      // An app that was never registered reads "not found" on some releases and "not registered" on others.
      case SMAppServiceStatusNotRegistered:
      case SMAppServiceStatusNotFound:
        return OpenAtLoginState::kOff;
    }
    return OpenAtLoginState::kOff;
  }
}

bool Write(bool on) {
  @autoreleasepool {
    if (!HasLoginItem()) {
      return false;
    }
    NSError* error = nil;
    const BOOL ok =
        on ? [SMAppService.mainAppService registerAndReturnError:&error]
           : [SMAppService.mainAppService unregisterAndReturnError:&error];
    if (!ok) {
      LOG(WARNING) << "clu: login item " << (on ? "add" : "remove")
                   << " refused: " << base::SysNSStringToUTF8(error.domain)
                   << " " << error.code;
    }
    return ok;
  }
}

}  // namespace

CluOpenAtLogin::Backend SystemOpenAtLogin() {
  return {base::BindRepeating(&Read), base::BindRepeating(&Write)};
}

}  // namespace clu
