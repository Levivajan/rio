// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/views/frame/clu_live_preview.h"

#include <algorithm>
#include <optional>
#include <utility>

#include "base/strings/strcat.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"

namespace clu {

namespace {

constexpr std::string_view kCalendar = "https://calendar.google.com/calendar/";

// The account a Calendar URL addresses, in one spelling: an address lowercased with its %40 decoded, an index without
// leading zeros. /calendar/u/<account>/..., else ?authuser=, else account 0. Nullopt for any other URL and for an
// empty selector.
std::optional<std::string> CalendarAccount(std::string_view url) {
  if (!url.starts_with(kCalendar)) {
    return std::nullopt;
  }
  url.remove_prefix(kCalendar.size());
  url = url.substr(0, url.find('#'));
  const size_t query_at = url.find('?');
  const std::string_view path = url.substr(0, query_at);
  std::string_view raw;
  if (path.starts_with("u/")) {
    raw = path.substr(2);
    raw = raw.substr(0, raw.find('/'));
  } else {
    raw = "0";
    if (query_at != std::string_view::npos) {
      for (std::string_view pair : base::SplitStringPiece(
               url.substr(query_at + 1), "&", base::KEEP_WHITESPACE,
               base::SPLIT_WANT_NONEMPTY)) {
        if (pair.starts_with("authuser=")) {
          raw = pair.substr(9);
          break;
        }
      }
    }
  }
  std::string account = base::ToLowerASCII(raw.substr(0, 254 * 3));
  base::ReplaceSubstringsAfterOffset(&account, 0, "%40", "@");
  if (account.empty()) {
    return std::nullopt;
  }
  if (std::ranges::all_of(account, base::IsAsciiDigit<char>)) {
    const size_t digit = account.find_first_not_of('0');
    account = digit == std::string::npos ? std::string("0")
                                         : account.substr(digit);
  }
  return account;
}

bool IsAddress(std::string_view account) {
  return account.find('@') != std::string_view::npos;
}

}  // namespace

std::string LivePreviewPageKey(std::string_view live_url) {
  // LivePreviewUrl() builds https://calendar.google.com/calendar/u/<account>/companion; the key ends at the account.
  const std::optional<std::string> account = CalendarAccount(live_url);
  if (!account) {
    return std::string(live_url);
  }
  return base::StrCat({kCalendar, "u/", *account});
}

std::vector<std::string> UseLivePreviewKey(std::vector<std::string>& recent,
                                           std::string_view key,
                                           size_t cap) {
  std::erase(recent, key);
  recent.insert(recent.begin(), std::string(key));
  std::vector<std::string> dropped;
  while (recent.size() > std::max<size_t>(cap, 1)) {
    dropped.push_back(std::move(recent.back()));
    recent.pop_back();
  }
  return dropped;
}

bool LivePreviewDayChanged(base::Time drawn_day, base::Time now) {
  return !drawn_day.is_null() && drawn_day != now.LocalMidnight();
}

bool LivePreviewDocumentOk(const LivePreviewDocument& document,
                           std::string_view key) {
  if (document.crashed || document.error || key.empty()) {
    return false;
  }
  if (LivePreviewPageKey(document.committed_url) == key) {
    return true;
  }
  // Google answered the account's address with its index, or its index with its address.
  const std::optional<std::string> want = CalendarAccount(key);
  const std::optional<std::string> got =
      CalendarAccount(document.committed_url);
  return want && got && IsAddress(*want) != IsAddress(*got);
}

LivePreviewStep NextLivePreviewStep(const KeptLivePreview* kept,
                                    std::string_view url,
                                    bool sized,
                                    base::Time now) {
  if (!kept || kept->crashed || kept->sized != sized) {
    return LivePreviewStep::kBuild;
  }
  // An error page or a sign-in page never passes the readiness checks, however long its checks run.
  if (kept->url != url || kept->failed) {
    return LivePreviewStep::kLoad;
  }
  if (kept->ready) {
    return LivePreviewDayChanged(kept->drawn_day, now) ? LivePreviewStep::kLoad
                                                       : LivePreviewStep::kKeep;
  }
  if (kept->checking) {
    return LivePreviewStep::kKeep;
  }
  // Checks that ran out never made it ready. A loaded document that may show (it drew late on a slow connection) is
  // checked again in place; one still loading after them loads again.
  return kept->loading ? LivePreviewStep::kLoad : LivePreviewStep::kCheck;
}

base::TimeDelta LivePreviewPlaceDelay(base::TimeTicks opened_at,
                                      base::TimeTicks grow_at,
                                      base::TimeTicks now) {
  if (!grow_at.is_null()) {
    return std::max(base::TimeDelta(), grow_at + kLivePreviewCardGrow - now);
  }
  if (opened_at.is_null()) {
    return base::TimeDelta();
  }
  return std::max(base::TimeDelta(), opened_at + kLivePreviewGrowWaitMax - now);
}

LivePreviewPlaceStep NextLivePreviewPlaceStep(
    const LivePreviewPlacement& placement) {
  if (!placement.page || (placement.sized && !placement.ready)) {
    return LivePreviewPlaceStep::kHide;
  }
  // A page already on the card only follows it.
  if (placement.shown) {
    return LivePreviewPlaceStep::kShow;
  }
  // Never shown first and trimmed after.
  if (placement.sized && !placement.trimmed) {
    return LivePreviewPlaceStep::kTrim;
  }
  return placement.wait.is_positive() ? LivePreviewPlaceStep::kWait
                                      : LivePreviewPlaceStep::kShow;
}

bool LivePreviewPlain(const KeptLivePreview* kept,
                      std::string_view url,
                      bool sized,
                      base::Time now) {
  return !kept || !kept->ready ||
         NextLivePreviewStep(kept, url, sized, now) != LivePreviewStep::kKeep;
}

bool LivePreviewStaleReloadDue(base::TimeTicks last_reload, base::TimeTicks now) {
  return last_reload.is_null() || now - last_reload >= kLivePreviewStaleReload;
}

bool LivePreviewAnswerFresh(base::TimeTicks answered_at, base::TimeTicks now) {
  return !answered_at.is_null() && now >= answered_at &&
         now - answered_at < kLivePreviewAnswerFresh;
}

bool LivePreviewOthersStay(LivePreviewPlaceStep step) {
  return step == LivePreviewPlaceStep::kShow;
}

LivePreviewDay LivePreviewDayOf(std::string_view answer) {
  if (answer == "grid") {
    return LivePreviewDay::kGrid;
  }
  return answer == "page" ? LivePreviewDay::kPage : LivePreviewDay::kNothing;
}

void LivePreviewReadiness::Restart() {
  const bool gave_up = gave_up_;
  *this = LivePreviewReadiness();
  checking_ = true;
  gave_up_ = gave_up;
}

LivePreviewReadiness::Step LivePreviewReadiness::Check(bool loading,
                                                       bool document_ok) {
  Step step;
  if (!checking_) {
    step.stop = true;
    return step;
  }
  // The budget counts from the document's load; a document that never stops loading is checked as loaded after
  // kLivePreviewMaxLoadingChecks.
  if (loading && ++loading_checks_ < kLivePreviewMaxLoadingChecks) {
    return step;
  }
  // A loaded sign-in or error page never shows, so its checks end at once. A redirect still on its
  // way is loading and never counts; one that commits the account's page later starts the checks over (Restart()).
  if (++checks_ >= kLivePreviewMaxChecks || (!loading && !document_ok)) {
    checking_ = false;
    gave_up_ = !ready_;
    step.stop = true;
    return step;
  }
  // One question at a time, and only on a document that may show.
  if (document_ok && !asking_) {
    asking_ = true;
    step.ask = true;
  }
  return step;
}

bool LivePreviewReadiness::OnDay(LivePreviewDay day, bool document_ok) {
  asking_ = false;
  if (!checking_ || !document_ok) {
    return false;
  }
  // Shown through the fallback, the checks go on until the grid draws (the script that found it just scrolled it to
  // the current hour) or their budget ends.
  if (ready_) {
    if (day != LivePreviewDay::kGrid) {
      return false;
    }
    checking_ = false;
    grid_ = true;
    return true;
  }
  if (day != LivePreviewDay::kGrid &&
      (day != LivePreviewDay::kPage || checks_ < kLivePreviewFallbackChecks)) {
    return false;
  }
  ready_ = true;
  gave_up_ = false;
  grid_ = day == LivePreviewDay::kGrid;
  checking_ = !grid_;
  return true;
}

bool LivePreviewReadiness::OnLateGrid(LivePreviewDay day, bool document_ok) {
  if (!ready_ || grid_ || !document_ok || day != LivePreviewDay::kGrid) {
    return false;
  }
  grid_ = true;
  checking_ = false;
  return true;
}

bool LivePreviewReadiness::Keeps(LivePreviewDay day) const {
  return day == LivePreviewDay::kGrid ||
         (!grid_ && day == LivePreviewDay::kPage);
}

CalendarLineSource CalendarLineSourceOf(const CalendarLineInputs& inputs) {
  if (inputs.tab_awake) {
    if (inputs.tab_on_calendar) {
      return CalendarLineSource::kTab;
    }
    return inputs.tab_loading_calendar ? CalendarLineSource::kKeep
                                       : CalendarLineSource::kNone;
  }
  return inputs.companion_grid ? CalendarLineSource::kCompanion
                               : CalendarLineSource::kNone;
}

bool CalendarReadSettled(const CalendarReadState& state) {
  return state.answered || state.window_over || state.drawn;
}

base::TimeDelta CalendarReadInterval(const CalendarReadState& state) {
  return state.answered || state.window_over ? kCalendarReadInterval
                                             : kCalendarRetryInterval;
}

base::TimeDelta LivePreviewRetryDelay(int retries) {
  return retries > 0 ? base::Seconds(60) : base::Seconds(30);
}

bool LivePreviewElsewhere(const LivePreviewDocument& document,
                          std::string_view key) {
  return !document.crashed && !document.error &&
         document.committed_url.starts_with("https://") &&
         !LivePreviewDocumentOk(document, key);
}

bool LivePreviewRetries(int retries,
                        const LivePreviewDocument& document,
                        std::string_view key) {
  // Only a web page under another key never passes, however often it loads. An error page, a dead renderer or a page
  // that never committed may once the network is back.
  return !LivePreviewElsewhere(document, key) ||
         retries < kLivePreviewMaxRetries;
}

CalendarLines::CalendarLines() = default;
CalendarLines::~CalendarLines() = default;

void CalendarLines::Read(const std::string& row, int64_t page) {
  rows_[row].reading = page;
}

void CalendarLines::Keep(const std::string& row) {
  if (const auto it = rows_.find(row); it != rows_.end()) {
    it->second.reading.reset();
  }
}

bool CalendarLines::OnAnswer(const std::string& row,
                             int64_t page,
                             bool settled,
                             std::string line) {
  const auto it = rows_.find(row);
  if (it == rows_.end() || it->second.reading != page) {
    return false;
  }
  Row& state = it->second;
  if (line.empty()) {
    // A page that has not drawn its events yet (a waking row's tab) keeps the line until it answers one or settles.
    if (!settled || state.line.empty()) {
      return false;
    }
    state.line.clear();
    return true;
  }
  state.answered = page;
  if (state.line == line) {
    return false;
  }
  state.line = std::move(line);
  return true;
}

bool CalendarLines::Answered(const std::string& row, int64_t page) const {
  const auto it = rows_.find(row);
  return it != rows_.end() && it->second.answered == page;
}

std::string CalendarLines::Line(const std::string& row) const {
  const auto it = rows_.find(row);
  return it != rows_.end() ? it->second.line : std::string();
}

}  // namespace clu
