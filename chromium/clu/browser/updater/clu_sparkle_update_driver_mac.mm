// Copyright 2026 The Rio Authors. All rights reserved.

#import <Foundation/Foundation.h>
#import <ServiceManagement/ServiceManagement.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/apple/bundle_locations.h"
#include "base/apple/foundation_util.h"
#include "base/apple/scoped_cftyperef.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/sys_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "url/gurl.h"
#include "clu/browser/updater/clu_update_rules.h"
#include "clu/browser/updater/clu_update_service.h"

// Sparkle 2 (chromium/sparkle.pin) runs Clu's updates. package.sh copies Sparkle.framework into
// Clu.app/Contents/Frameworks and writes SUFeedURL, SUPublicEDKey and the automatic-update keys into Info.plist; the
// build links nothing of it, so a dev build simply has no updater. Clu loads the framework at run time, the way Brave
// does, and calls the few methods declared below (Sparkle 2.10.1 headers SPUUpdater.h, SPUStandardUserDriver.h,
// SUAppcastItem.h, SPUUpdaterDelegate.h). Sparkle checks, downloads, verifies the EdDSA signature and installs; the
// delegate turns its events into app.update (CluUpdateService).

@protocol CluSPUUpdater <NSObject>
- (instancetype)initWithHostBundle:(NSBundle*)hostBundle
                 applicationBundle:(NSBundle*)applicationBundle
                        userDriver:(id)userDriver
                          delegate:(id)delegate;
- (BOOL)startUpdater:(NSError**)error;
- (void)checkForUpdatesInBackground;
@property(nonatomic, readonly) BOOL sessionInProgress;
// Sparkle keeps both in the app's user defaults (SUEnableAutomaticChecks, SUAutomaticallyUpdate), over Info.plist's.
@property(nonatomic) BOOL automaticallyChecksForUpdates;
@property(nonatomic) BOOL automaticallyDownloadsUpdates;
// SUScheduledCheckInterval, in seconds.
@property(nonatomic) NSTimeInterval updateCheckInterval;
@end

@protocol CluSPUStandardUserDriver <NSObject>
- (instancetype)initWithHostBundle:(NSBundle*)hostBundle delegate:(id)delegate;
@end

@protocol CluSUAppcastItem <NSObject>
// sparkle:version (package.sh writes the CFBundleVersion) and sparkle:shortVersionString (CFBundleShortVersionString,
// which every Rio build shares).
@property(nonatomic, copy, readonly) NSString* versionString;
@property(nonatomic, copy, readonly) NSString* displayVersionString;
@end

namespace clu {
class CluSparkleUpdateDriver;
}  // namespace clu

@interface CluSparkleDelegate : NSObject
- (instancetype)initWithDriver:(clu::CluSparkleUpdateDriver*)driver;
- (void)detach;
@end

// Reads a feed's <item>s as Sparkle would see them (clu::FeedItem). The parser resolves no external entities.
@interface CluFeedParser : NSObject <NSXMLParserDelegate>
- (std::optional<std::vector<clu::FeedItem>>)parse:(NSData*)data;
@end

namespace clu {

namespace {

// SUErrors.h: SUSparkleErrorDomain, SUNoUpdateError. "No update" also arrives as an abort with this code.
NSString* const kSparkleErrorDomain = @"SUSparkleErrorDomain";
constexpr NSInteger kSparkleNoUpdateError = 1001;

// How long the feed read may take, and how the check after a replace waits for Sparkle's session to end (its
// next-check scheduling holds the session for up to 7 s while it probes the installer).
constexpr NSTimeInterval kFeedTimeoutSeconds = 60;
constexpr base::TimeDelta kReplaceCheckDelay = base::Seconds(2);
constexpr int kReplaceCheckAttempts = 30;

std::string BuildOf(id item) {
  if (![item respondsToSelector:@selector(versionString)]) {
    return std::string();
  }
  return base::SysNSStringToUTF8(base::apple::ObjCCast<NSString>(
      [(id<CluSUAppcastItem>)item versionString]));
}

std::string ShortVersionOf(id item) {
  if (![item respondsToSelector:@selector(displayVersionString)]) {
    return std::string();
  }
  return base::SysNSStringToUTF8(
      base::apple::ObjCCast<NSString>([(id<CluSUAppcastItem>)item
          displayVersionString]));
}

std::string MessageOf(NSError* error) {
  return error ? base::SysNSStringToUTF8(error.localizedDescription)
               : std::string("unknown error");
}

bool IsNoUpdate(NSError* error) {
  return [error.domain isEqualToString:kSparkleErrorDomain] &&
         error.code == kSparkleNoUpdateError;
}

}  // namespace

class CluSparkleUpdateDriver : public CluUpdateDriver {
 public:
  CluSparkleUpdateDriver() = default;
  CluSparkleUpdateDriver(const CluSparkleUpdateDriver&) = delete;
  CluSparkleUpdateDriver& operator=(const CluSparkleUpdateDriver&) = delete;
  ~CluSparkleUpdateDriver() override { [delegate_ detach]; }

  // CluUpdateDriver:
  bool Start(Client* client) override {
    NSBundle* host = base::apple::OuterBundle();
    NSDictionary* info = host.infoDictionary;
    const base::expected<UpdateConfig, std::string> config = ParseUpdateConfig(
        base::SysNSStringToUTF8(
            base::apple::ObjCCast<NSString>(info[@"SUFeedURL"])),
        base::SysNSStringToUTF8(
            base::apple::ObjCCast<NSString>(info[@"SUPublicEDKey"])));
    if (!config.has_value()) {
      VLOG(1) << "Clu update: off, " << config.error();
      return false;
    }
    const base::FilePath framework = base::apple::OuterBundlePath()
                                         .Append("Contents")
                                         .Append("Frameworks")
                                         .Append("Sparkle.framework");
    NSBundle* sparkle = [NSBundle
        bundleWithPath:base::apple::FilePathToNSString(framework)];
    NSError* error = nil;
    if (!sparkle || ![sparkle loadAndReturnError:&error]) {
      LOG(WARNING) << "Clu update: off, Sparkle did not load: "
                   << MessageOf(error);
      return false;
    }
    Class updater_class = NSClassFromString(@"SPUUpdater");
    Class user_driver_class = NSClassFromString(@"SPUStandardUserDriver");
    if (!updater_class || !user_driver_class) {
      LOG(WARNING) << "Clu update: off, Sparkle has no SPUUpdater";
      return false;
    }
    client_ = client;
    feed_url_ = config->feed_url.spec();
    delegate_ = [[CluSparkleDelegate alloc] initWithDriver:this];
    // Sparkle's own windows show only where Sparkle needs the user (an update that cannot install silently); Clu's
    // sidebar shows a ready update.
    user_driver_ = [(id<CluSPUStandardUserDriver>)[user_driver_class alloc]
        initWithHostBundle:host
                  delegate:nil];
    updater_ = [(id<CluSPUUpdater>)[updater_class alloc]
        initWithHostBundle:host
         applicationBundle:host
                userDriver:user_driver_
                  delegate:delegate_];
    if (![updater_ startUpdater:&error]) {
      LOG(WARNING) << "Clu update: off, " << MessageOf(error);
      [delegate_ detach];
      delegate_ = nil;
      updater_ = nil;
      user_driver_ = nil;
      client_ = nullptr;
      return false;
    }
    return true;
  }

  void CheckNow() override {
    // A session Sparkle runs already reports its own events.
    if (updater_ && !updater_.sessionInProgress) {
      [updater_ checkForUpdatesInBackground];
    }
  }

  void SetAutomatic(bool automatic) override {
    if (!updater_) {
      return;
    }
    // Off stops the scheduled checks and the silent downloads; "Check for Updates…" still checks, and downloads
    // through SetDownloads().
    updater_.automaticallyChecksForUpdates = automatic;
    updater_.automaticallyDownloadsUpdates = automatic;
  }

  void SetDownloads(bool downloads) override {
    // checkForUpdatesInBackground downloads silently and reaches willInstallUpdateOnQuit only with this on; off, it
    // would show Sparkle's own update alert.
    if (updater_) {
      updater_.automaticallyDownloadsUpdates = downloads;
    }
  }

  bool InstallNow() override {
    if (!install_) {
      return false;
    }
    // Sparkle quits Clu (the normal quit path, so pages may still ask to stay), installs and relaunches. It may be
    // called again if the quit is cancelled.
    install_();
    return true;
  }

  base::TimeDelta CheckInterval() const override {
    // Sparkle's own floor is an hour too.
    const NSTimeInterval seconds = updater_ ? updater_.updateCheckInterval : 0;
    return std::max(base::Seconds(seconds), base::Hours(1));
  }

  void FetchFeed(FeedCallback callback) override {
    NSURL* url = [NSURL URLWithString:base::SysUTF8ToNSString(feed_url_)];
    if (!updater_ || !url) {
      std::move(callback).Run(std::nullopt);
      return;
    }
    // Like Sparkle's own check: no cookies, no cache, nothing stored.
    NSURLSessionConfiguration* config =
        NSURLSessionConfiguration.ephemeralSessionConfiguration;
    config.HTTPShouldSetCookies = NO;
    config.requestCachePolicy = NSURLRequestReloadIgnoringLocalCacheData;
    config.timeoutIntervalForRequest = kFeedTimeoutSeconds;
    config.timeoutIntervalForResource = kFeedTimeoutSeconds;
    NSURLSession* session = [NSURLSession sessionWithConfiguration:config];
    scoped_refptr<base::SequencedTaskRunner> reply =
        base::SequencedTaskRunner::GetCurrentDefault();
    base::WeakPtr<CluSparkleUpdateDriver> weak = weak_factory_.GetWeakPtr();
    __block FeedCallback done = std::move(callback);
    NSURLSessionDataTask* task = [session
          dataTaskWithURL:url
        completionHandler:^(NSData* data, NSURLResponse* response,
                            NSError* error) {
          std::optional<std::vector<FeedItem>> items;
          NSHTTPURLResponse* http =
              base::apple::ObjCCast<NSHTTPURLResponse>(response);
          // A redirect may only land where a feed may be (GitHub's latest/download redirects to its asset host).
          if (!error && http && http.statusCode == 200 && data &&
              data.length <= kMaxUpdateFeedBytes &&
              IsAllowedFeedUrl(GURL(base::SysNSStringToUTF8(
                  http.URL.absoluteString)))) {
            items = [[[CluFeedParser alloc] init] parse:data];
          }
          reply->PostTask(
              FROM_HERE,
              base::BindOnce(
                  [](base::WeakPtr<CluSparkleUpdateDriver> driver,
                     FeedCallback done,
                     std::optional<std::vector<FeedItem>> items) {
                    if (driver) {
                      std::move(done).Run(std::move(items));
                    }
                  },
                  weak, std::move(done), std::move(items)));
        }];
    [task resume];
    [session finishTasksAndInvalidate];
  }

  bool ReplaceReadyUpdate() override {
    NSString* bundle_id = base::apple::OuterBundle().bundleIdentifier;
    if (!install_ || !updater_ || !bundle_id) {
      return false;
    }
    // Sparkle 2.10.1 holds the cycle open while its installer waits for Rio to quit (Rio takes the install over from
    // willInstallUpdateOnQuit), and while that installer runs it checks no feed. Sparkle's own launcher removes this
    // launchd job before it starts a new install (SUInstallerLauncher.m); Rio removes it the same way, the waiting
    // installer exits without touching the app, Sparkle aborts the held cycle, and the check that follows
    // (OnCycleFinished()) downloads the newest build and hands it to willInstallUpdateOnQuit again.
    NSString* label = [bundle_id stringByAppendingString:@"-sparkle-updater"];
    CFErrorRef cf_error = nullptr;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    const bool removed =
        SMJobRemove(kSMDomainUserLaunchd, (__bridge CFStringRef)label,
                    /*auth=*/nullptr, /*wait=*/false, &cf_error);
#pragma clang diagnostic pop
    base::apple::ScopedCFTypeRef<CFErrorRef> scoped_error(cf_error);
    if (!removed) {
      // A system-domain install (an app folder that needs an admin) or no such job: the waiting update stays.
      std::string reason = "no installer job";
      if (scoped_error) {
        base::apple::ScopedCFTypeRef<CFStringRef> text(
            CFErrorCopyDescription(scoped_error.get()));
        reason = base::SysCFStringRefToUTF8(text.get());
      }
      LOG(WARNING) << "Clu update: the waiting update stays, " << reason;
      return false;
    }
    install_ = nil;
    replacing_ = true;
    return true;
  }

  // The held cycle ended: after a replace, check again once Sparkle's session is over.
  void OnCycleFinished() {
    if (!replacing_) {
      return;
    }
    replacing_ = false;
    CheckAfterReplace(kReplaceCheckAttempts);
  }

  Client* client() { return client_; }
  // The checked feed. Sparkle would also take one from user defaults (the deprecated setFeedURL:); the delegate
  // answers with this one, so only what package.sh wrote and the rules accepted is ever read.
  const std::string& feed_url() const { return feed_url_; }
  void set_install(void (^install)(void)) { install_ = install; }

 private:
  raw_ptr<Client> client_ = nullptr;
  std::string feed_url_;
  CluSparkleDelegate* __strong delegate_;
  id __strong user_driver_;
  id<CluSPUUpdater> __strong updater_;
  void (^__strong install_)(void);
  // ReplaceReadyUpdate() dropped the waiting update; the held cycle has not ended yet.
  bool replacing_ = false;
  base::WeakPtrFactory<CluSparkleUpdateDriver> weak_factory_{this};

  void CheckAfterReplace(int attempts_left) {
    if (!updater_ || attempts_left <= 0) {
      return;
    }
    if (!updater_.sessionInProgress) {
      [updater_ checkForUpdatesInBackground];
      return;
    }
    base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE,
        base::BindOnce(&CluSparkleUpdateDriver::CheckAfterReplace,
                       weak_factory_.GetWeakPtr(), attempts_left - 1),
        kReplaceCheckDelay);
  }
};

std::unique_ptr<CluUpdateDriver> CreatePlatformUpdateDriver() {
  return std::make_unique<CluSparkleUpdateDriver>();
}

}  // namespace clu

@implementation CluSparkleDelegate {
  raw_ptr<clu::CluSparkleUpdateDriver> _driver;
}

- (instancetype)initWithDriver:(clu::CluSparkleUpdateDriver*)driver {
  if ((self = [super init])) {
    _driver = driver;
  }
  return self;
}

- (void)detach {
  _driver = nullptr;
}

- (clu::CluUpdateDriver::Client*)client {
  return _driver ? _driver->client() : nullptr;
}

// SPUUpdaterDelegate. Sparkle calls these on the main thread, which is the browser's UI thread.

- (NSString*)feedURLStringForUpdater:(id)updater {
  return _driver ? base::SysUTF8ToNSString(_driver->feed_url()) : nil;
}

- (BOOL)updater:(id)updater
    mayPerformUpdateCheck:(NSInteger)updateCheck
                    error:(NSError**)error {
  if (auto* client = [self client]) {
    client->OnCheckStarted();
  }
  return YES;
}

- (void)updater:(id)updater didFindValidUpdate:(id)item {
  if (auto* client = [self client]) {
    client->OnUpdateFound(clu::BuildOf(item), clu::ShortVersionOf(item));
  }
}

- (void)updaterDidNotFindUpdate:(id)updater error:(NSError*)error {
  if (auto* client = [self client]) {
    client->OnUpdateNotFound();
  }
}

- (void)updater:(id)updater
    failedToDownloadUpdate:(id)item
                     error:(NSError*)error {
  if (auto* client = [self client]) {
    client->OnUpdateError(clu::MessageOf(error));
  }
}

// Downloaded and verified: Clu keeps the install block for its Relaunch button and takes over the reminder, so
// Sparkle shows no window of its own. Sparkle still installs when Clu quits.
- (BOOL)updater:(id)updater
       willInstallUpdateOnQuit:(id)item
    immediateInstallationBlock:(void (^)(void))immediateInstallHandler {
  if (!_driver) {
    return NO;
  }
  _driver->set_install(immediateInstallHandler);
  if (auto* client = [self client]) {
    client->OnUpdateReady(clu::BuildOf(item), clu::ShortVersionOf(item));
  }
  return YES;
}

- (void)updater:(id)updater didAbortWithError:(NSError*)error {
  if (clu::IsNoUpdate(error)) {
    return;
  }
  if (auto* client = [self client]) {
    client->OnUpdateError(clu::MessageOf(error));
  }
}

- (void)updater:(id)updater
    didFinishUpdateCycleForUpdateCheck:(NSInteger)updateCheck
                                 error:(NSError*)error {
  if (auto* client = [self client]) {
    client->OnCycleFinished();
  }
  if (_driver) {
    _driver->OnCycleFinished();
  }
}

@end

namespace {

NSString* const kSparkleNamespace =
    @"http://www.andymatuschak.org/xml-namespaces/sparkle";
// The longest text of one field read; anything longer is junk the rules refuse anyway.
constexpr NSUInteger kMaxFieldLength = 256;

}  // namespace

@implementation CluFeedParser {
  std::vector<clu::FeedItem> _items;
  std::optional<clu::FeedItem> _item;
  // The sparkle field being read (version, shortVersionString, minimumSystemVersion) and its text so far.
  NSString* __strong _field;
  NSMutableString* __strong _text;
}

- (std::optional<std::vector<clu::FeedItem>>)parse:(NSData*)data {
  NSXMLParser* parser = [[NSXMLParser alloc] initWithData:data];
  parser.delegate = self;
  parser.shouldProcessNamespaces = YES;
  parser.shouldResolveExternalEntities = NO;
  if (![parser parse]) {
    return std::nullopt;
  }
  return std::move(_items);
}

- (void)parser:(NSXMLParser*)parser
    didStartElement:(NSString*)name
       namespaceURI:(NSString*)namespaceURI
      qualifiedName:(NSString*)qualifiedName
         attributes:(NSDictionary<NSString*, NSString*>*)attributes {
  const BOOL sparkle = [namespaceURI isEqualToString:kSparkleNamespace];
  if (!sparkle && namespaceURI.length == 0 && [name isEqualToString:@"item"]) {
    _item.emplace();
    return;
  }
  if (!_item) {
    return;
  }
  if (sparkle && ([name isEqualToString:@"version"] ||
                  [name isEqualToString:@"shortVersionString"] ||
                  [name isEqualToString:@"minimumSystemVersion"])) {
    _field = name;
    _text = [NSMutableString string];
  } else if (sparkle && ([name isEqualToString:@"channel"] ||
                         [name isEqualToString:@"informationalUpdate"])) {
    _item->other_channel = true;
  } else if (namespaceURI.length == 0 &&
             [name isEqualToString:@"enclosure"]) {
    // Older feeds put the versions on the enclosure; the elements win.
    NSString* version = attributes[@"sparkle:version"];
    NSString* shown = attributes[@"sparkle:shortVersionString"];
    if (version && _item->build.empty()) {
      _item->build = base::SysNSStringToUTF8(
          [version substringToIndex:MIN(version.length, kMaxFieldLength)]);
    }
    if (shown && _item->short_version.empty()) {
      _item->short_version = base::SysNSStringToUTF8(
          [shown substringToIndex:MIN(shown.length, kMaxFieldLength)]);
    }
  }
}

- (void)parser:(NSXMLParser*)parser foundCharacters:(NSString*)string {
  if (_text && _text.length + string.length <= kMaxFieldLength) {
    [_text appendString:string];
  }
}

- (void)parser:(NSXMLParser*)parser
    didEndElement:(NSString*)name
     namespaceURI:(NSString*)namespaceURI
    qualifiedName:(NSString*)qualifiedName {
  if (_item && _text && [name isEqualToString:_field]) {
    const std::string text = base::SysNSStringToUTF8(_text);
    if ([name isEqualToString:@"version"]) {
      _item->build = text;
    } else if ([name isEqualToString:@"shortVersionString"]) {
      _item->short_version = text;
    } else {
      _item->minimum_system = text;
    }
    _field = nil;
    _text = nil;
    return;
  }
  if (_item && namespaceURI.length == 0 && [name isEqualToString:@"item"]) {
    if (_items.size() < clu::kMaxUpdateFeedItems) {
      _items.push_back(std::move(*_item));
    }
    _item.reset();
  }
}

@end
