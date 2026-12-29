// Copyright 2026 The Rio Authors. All rights reserved.

#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>

#include <string>
#include <utility>
#include <vector>

#include "base/apple/foundation_util.h"
#include "base/strings/sys_string_conversions.h"
#include "clu/browser/importer/clu_browser_export.h"
#include "clu/browser/importer/clu_import_rules.h"
#include "clu/browser/importer/clu_sidebar_file.h"

namespace clu {

namespace {

std::string StringOf(id value) {
  NSString* text = base::apple::ObjCCast<NSString>(value);
  return text ? base::SysNSStringToUTF8(text) : std::string();
}

}  // namespace

void OpenFullDiskAccessSettings() {
  [NSWorkspace.sharedWorkspace
      openURL:[NSURL URLWithString:@"x-apple.systempreferences:com.apple.settings.PrivacySecurity.extension?"
                                   @"Privacy_AllFiles"]];
}

void ReadSidebarPreferences(base::span<const uint8_t> plist, SidebarSettings& settings) {
  @autoreleasepool {
    NSData* data = [NSData dataWithBytes:plist.data() length:plist.size()];
    NSDictionary* root = base::apple::ObjCCast<NSDictionary>(
        [NSPropertyListSerialization propertyListWithData:data
                                                  options:NSPropertyListImmutable
                                                   format:nil
                                                    error:nil]);
    settings.archive_after_hours = ArchiveHoursFromName(StringOf(root[@"autoArchiveTimeThreshold"]));
    if (NSNumber* full = base::apple::ObjCCast<NSNumber>(root[@"toolbarShowFullURLsEnabledPreference"])) {
      settings.full_url = full.boolValue;
    }
  }
}

std::optional<std::vector<RawBookmark>> ParseBookmarksPlist(base::span<const uint8_t> plist) {
  @autoreleasepool {
    NSData* data = [NSData dataWithBytes:plist.data() length:plist.size()];
    NSDictionary* root = base::apple::ObjCCast<NSDictionary>(
        [NSPropertyListSerialization propertyListWithData:data
                                                  options:NSPropertyListImmutable
                                                   format:nil
                                                    error:nil]);
    if (!base::apple::ObjCCast<NSArray>(root[@"Children"])) {
      return std::nullopt;
    }
    std::vector<RawBookmark> out;
    struct Step {
      NSDictionary* __strong node;
      int parent;
      bool root;
    };
    std::vector<Step> stack;
    auto push = [&](NSDictionary* folder, int parent, bool is_root) {
      NSArray* children = base::apple::ObjCCast<NSArray>(folder[@"Children"]);
      for (id child in [children reverseObjectEnumerator]) {
        if (NSDictionary* node = base::apple::ObjCCast<NSDictionary>(child)) {
          stack.push_back({node, parent, is_root});
        }
      }
    };
    push(root, -1, true);
    while (!stack.empty() && out.size() < kMaxImportItems * 4) {
      const Step step = stack.back();
      stack.pop_back();
      const std::string type = StringOf(step.node[@"WebBookmarkType"]);
      RawBookmark row{.id = StringOf(step.node[@"WebBookmarkUUID"]), .parent = step.parent};
      if (type == "WebBookmarkTypeLeaf") {
        row.url = StringOf(step.node[@"URLString"]);
        row.title = StringOf(base::apple::ObjCCast<NSDictionary>(step.node[@"URIDictionary"])[@"title"]);
        out.push_back(std::move(row));
      } else if (type == "WebBookmarkTypeList") {
        row.folder = true;
        row.title = StringOf(step.node[@"Title"]);
        // The two built-in roots have fixed internal names.
        if (step.root && row.title == "BookmarksBar") {
          row.title = "Bookmarks bar";
        } else if (step.root && row.title == "BookmarksMenu") {
          row.title = "Bookmarks menu";
        } else if (step.root && row.title == "com.apple.ReadingList") {
          row.title = "Reading list";
        }
        out.push_back(std::move(row));
        push(step.node, static_cast<int>(out.size()) - 1, false);
      }
    }
    return out;
  }
}

}  // namespace clu
