// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/agent/clu_agent_icon.h"

#import <AppKit/AppKit.h>

#include <optional>
#include <utility>
#include <vector>

#include "base/apple/foundation_util.h"
#include "base/strings/sys_string_conversions.h"
#include "clu/browser/agent/clu_agent_rules.h"
#include "skia/ext/skia_utils_mac.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/gfx/codec/png_codec.h"

namespace clu {
namespace {

// `icon` drawn at kAgentIconPixels square (an app icon has every size; NSImage picks the closest), as a data URL.
std::string IconUrl(NSImage* icon) {
  if (!icon) {
    return std::string();
  }
  NSImage* sized = [icon copy];
  sized.size = NSMakeSize(kAgentIconPixels, kAgentIconPixels);
  const SkBitmap bitmap = skia::NSImageToSkBitmap(sized, /*is_opaque=*/false);
  if (bitmap.drawsNothing()) {
    return std::string();
  }
  std::optional<std::vector<uint8_t>> png = gfx::PNGCodec::EncodeBGRASkBitmap(bitmap, /*discard_transparency=*/false);
  return png ? AgentIconDataUrl(*png) : std::string();
}

// The running app of `pid` when its bundle is an app's own (a helper inside another app's bundle doesn't count).
NSRunningApplication* TopLevelApp(int pid) {
  NSRunningApplication* app = [NSRunningApplication runningApplicationWithProcessIdentifier:pid];
  NSString* path = app.bundleURL.path;
  return path && IsTopLevelAppBundle(base::SysNSStringToUTF8(path)) ? app : nil;
}

}  // namespace

base::FilePath AgentPeerAppPath(base::ProcessId pid, std::string* bundle_id) {
  if (pid == base::kNullProcessId) {
    return base::FilePath();
  }
  const std::optional<int> owner = AgentAppProcess(
      pid, base::GetCurrentProcId(), [](int p) { return static_cast<int>(base::GetParentProcessId(p)); },
      [](int p) { return TopLevelApp(p) != nil; });
  NSRunningApplication* app = owner ? TopLevelApp(*owner) : nil;
  NSString* path = app.bundleURL.path;
  if (bundle_id && path) {
    *bundle_id = app.bundleIdentifier ? base::SysNSStringToUTF8(app.bundleIdentifier) : std::string();
  }
  return path ? base::apple::NSStringToFilePath(path) : base::FilePath();
}

std::string AgentAppIconUrl(const std::vector<std::string_view>& bundle_ids) {
  NSWorkspace* workspace = NSWorkspace.sharedWorkspace;
  for (std::string_view id : bundle_ids) {
    NSURL* url = [workspace URLForApplicationWithBundleIdentifier:base::SysUTF8ToNSString(id)];
    if (url.path) {
      std::string icon = IconUrl([workspace iconForFile:url.path]);
      if (!icon.empty()) {
        return icon;
      }
    }
  }
  return std::string();
}

std::string AgentAppPathIconUrl(const base::FilePath& app) {
  if (app.empty()) {
    return std::string();
  }
  return IconUrl([NSWorkspace.sharedWorkspace iconForFile:base::apple::FilePathToNSString(app)]);
}

AgentIcon LoadAgentIcon(std::vector<std::string_view> bundle_ids, base::FilePath peer_app) {
  std::string icon = AgentAppIconUrl(bundle_ids);
  if (!icon.empty()) {
    return {std::move(icon), true};
  }
  return {AgentAppPathIconUrl(peer_app), false};
}

}  // namespace clu
