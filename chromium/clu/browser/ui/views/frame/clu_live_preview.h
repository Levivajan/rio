// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_UI_VIEWS_FRAME_CLU_LIVE_PREVIEW_H_
#define CLU_BROWSER_UI_VIEWS_FRAME_CLU_LIVE_PREVIEW_H_

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/time/time.h"

// The rules CluShell keeps the hover card's live pages by. Pure, so clu_unittests covers them
// without a browser; clu_live_preview_unittest.cc.
namespace clu {

// A window keeps one Calendar page for each of up to 3 accounts (u/0, u/1, u/2); a fourth closes the one hovered
// longest ago.
inline constexpr size_t kLivePreviewKeptPages = 3;
// The card's grow (tabs.css .clu-live-card: clu-mail-card-in over var(--t-fast)), counted from the overlay's
// animationstart (tabs.hover `growing`). A page lands on the card only once it has grown in.
inline constexpr base::TimeDelta kLivePreviewCardGrow = base::Milliseconds(100);
// A card whose overlay never reports its grow (a busy overlay renderer) still gets its page this long after it
// opened.
inline constexpr base::TimeDelta kLivePreviewGrowWaitMax =
    base::Milliseconds(300);
// The readiness checks run 100 ms apart. Their budget counts from the document's load: 10 s of checks
// on a loaded document, after up to 30 s of a document that never stops loading. A page is ready once the day grid
// script found the companion's day grid on the page's current document, or, 5 s after the load, once it found the
// page drawn without one (Google's day view in a shape the script does not know): the drawn page shows, unscrolled,
// rather than the bare frame.
inline constexpr base::TimeDelta kLivePreviewCheckEvery = base::Milliseconds(100);
inline constexpr int kLivePreviewMaxChecks = 100;
inline constexpr int kLivePreviewFallbackChecks = 50;
inline constexpr int kLivePreviewMaxLoadingChecks = 300;
// A page ready through the fallback whose checks ran out runs the day grid script again this often while the card
// shows it, until the grid draws (LivePreviewReadiness::Rechecks()).
inline constexpr base::TimeDelta kLivePreviewRecheckEvery =
    base::Milliseconds(500);
// A companion page built in the background for an asleep row (CluShell::KeepLivePreviewPage()) that failed or never
// became ready tries again as a hover would (kLoad or kCheck), 30 s after it gave up the first time and 60 s after
// each later time, so a dead network never loops.
base::TimeDelta LivePreviewRetryDelay(int retries);

// The page a live URL is kept under: Calendar's account (https://calendar.google.com/calendar/u/<account>), whatever
// view and date follow it, so the tab moving to another week or to Month keeps the same page. The account is read
// however the URL spells it: an address in any case or with %40, an index with leading zeros, ?authuser=, or no
// selector at all (account 0). Any other URL is its own key.
std::string LivePreviewPageKey(std::string_view live_url);

// Moves `key` to the front of `recent` (most recently hovered first) and returns the keys past `cap`, oldest last,
// which the caller closes.
std::vector<std::string> UseLivePreviewKey(std::vector<std::string>& recent,
                                           std::string_view key,
                                           size_t cap = kLivePreviewKeptPages);

// Whether a page that last drew on `drawn_day` (a local midnight; null for one that never drew) shows a past day as
// Today at `now`.
bool LivePreviewDayChanged(base::Time drawn_day, base::Time now);

// What a page has committed. Only a live renderer with a committed, non-error document under the page's own key
// (Calendar's account, never accounts.google.com or Chromium's error page) may pass the readiness checks. Google may
// answer an account's address with its index or the other way round (/calendar/u/me@x.com/ redirected to
// /calendar/u/1/): that is the same account. Two different indices or two different addresses never are.
struct LivePreviewDocument {
  bool crashed = false;
  // The primary main frame is an error document, or the last committed entry is PAGE_TYPE_ERROR.
  bool error = false;
  std::string committed_url;
};
bool LivePreviewDocumentOk(const LivePreviewDocument& document,
                           std::string_view key);
// Whether a background page that gave up tries again (LivePreviewRetryDelay()). One Google sent
// somewhere it never passes the checks (signed out: accounts.google.com; another account) stops after
// kLivePreviewMaxRetries tries instead of loading again every 60 s all day; an error page (no network yet) keeps
// trying. The next hover still loads it, and a new day gives it its tries again (CluShell::RefreshLivePreviews()).
inline constexpr int kLivePreviewMaxRetries = 3;
// Whether Google sent the account's page somewhere else, a web page that loaded under another key (signed out:
// accounts.google.com; cookies cleared; another account). An error page (offline), a dead renderer or a page that never
// committed is not: it may pass once the network is back.
bool LivePreviewElsewhere(const LivePreviewDocument& document,
                          std::string_view key);
bool LivePreviewRetries(int retries,
                        const LivePreviewDocument& document,
                        std::string_view key);

// The account's kept page, as the next hover finds it.
struct KeptLivePreview {
  bool crashed = false;
  // The readiness checks passed on its current document.
  bool ready = false;
  // The readiness checks still run on it.
  bool checking = false;
  // Loaded, and its document may not show (LivePreviewDocumentOk()): an error page, a sign-in page.
  bool failed = false;
  // Still loading its document.
  bool loading = false;
  std::string url;
  // Laid out at a viewport (Calendar's page), not at the card's size.
  bool sized = false;
  base::Time drawn_day;
  // Its last checks gave up before it was ready (LivePreviewReadiness::gave_up()).
  bool gave_up = false;
};

enum class LivePreviewStep {
  // No usable page (none yet, a dead renderer, a sized page for an unsized card or back): build one; the card shows
  // its frame until it is ready.
  kBuild,
  // Keep the page: show it now if it is ready, else once its running checks pass.
  kKeep,
  // Load `url` in the same page (another view, a new day, a failed document, or checks that ran out while it was
  // still loading); the card shows its frame until the new document is ready.
  kLoad,
  // Check the loaded document again without loading it (checks that ran out on a document that may show): a page
  // that drew late on a slow connection is never thrown away.
  kCheck,
};
// What the next hover does with the account's kept page (null for none) for `url`.
LivePreviewStep NextLivePreviewStep(const KeptLivePreview* kept,
                                    std::string_view url,
                                    bool sized,
                                    base::Time now);

// How long a ready page waits before it lands on the card: the rest of the grow counted from the overlay's
// animationstart (`grow_at`), else, with no report yet, the rest of kLivePreviewGrowWaitMax from when the card opened
// (`opened_at`). Zero for neither.
base::TimeDelta LivePreviewPlaceDelay(base::TimeTicks opened_at,
                                      base::TimeTicks grow_at,
                                      base::TimeTicks now);

// What placing the open card's page does now.
struct LivePreviewPlacement {
  // The open card's account has a page.
  bool page = false;
  // Calendar's page, laid out at a viewport; a page sized to the card has no checks and shows at once.
  bool sized = false;
  // The readiness checks passed on its current document, on the day it is now, and that document may still show
  // (LivePreviewDocumentOk()).
  bool ready = false;
  bool shown = false;
  // Its day grid was scrolled to the current hour again since it was last hidden.
  bool trimmed = false;
  // LivePreviewPlaceDelay().
  base::TimeDelta wait;
};
enum class LivePreviewPlaceStep {
  // Nothing may show: the card is its bare frame, and no other account's page stays on it.
  kHide,
  // Scroll the day grid to the current hour again first (a page kept since earlier, or redrawn), then place again.
  kTrim,
  // Wait out the card's grow, then place again.
  kWait,
  // Show it (or move it with the card).
  kShow,
};
LivePreviewPlaceStep NextLivePreviewPlaceStep(
    const LivePreviewPlacement& placement);

// Whether the account's card is the plain card (the row's icon and title) rather than the day view. The
// day view only for a kept page that is ready and that this hover keeps (NextLivePreviewStep() kKeep for `url`,
// `sized` at `now`); every other card is plain from its first frame: no page yet (a first
// hover), a page loading or on its checks, a dead renderer, a page from an earlier day, and one that gave up (signed
// out, an error page, nothing drawn). The bare frame never shows while a page gets ready; the plain card becomes the
// day view the moment its page is ready (CluShell::SetOnLivePreviewChange()). An open day view whose page goes back to
// its checks (Calendar redrawing it, a new day, a dead renderer) turns plain until the page is ready again.
bool LivePreviewPlain(const KeptLivePreview* kept,
                      std::string_view url,
                      bool sized,
                      base::Time now);

// A page the day grid script made ready this recently (it scrolled the grid to the current hour, or found the page
// drawn) shows on the plain card turning into the day view without running it again first: the page lands in the same
// task, never after a bare frame. Every other show runs the script again first (kTrim).
inline constexpr base::TimeDelta kLivePreviewAnswerFresh = base::Seconds(1);
bool LivePreviewAnswerFresh(base::TimeTicks answered_at, base::TimeTicks now);

// A kept day page the day events script finds showing another day than the account's today (it loaded
// before the account's midnight, which need not be the Mac's) loads again, at most once every
// kLivePreviewStaleReload, so a page that keeps looking stale never reloads in a loop.
inline constexpr base::TimeDelta kLivePreviewStaleReload = base::Minutes(1);
bool LivePreviewStaleReloadDue(base::TimeTicks last_reload, base::TimeTicks now);

// The line the day view shows at its top when nothing is left today (no meeting later today and none
// going on). One string, so the copy changes in one place.
inline constexpr char kLivePreviewNothingLeft[] = "Nothing else today";

// Whether another account's page the card showed may stay up through `step`. Only a page landing
// on the card (kShow) keeps it, for one task, so the card never blinks between two drawn pages. While the card's own
// page is hidden, trimmed or waiting, the other account's page goes at once: it is never left showing for the wrong
// row, nor where the card was.
bool LivePreviewOthersStay(LivePreviewPlaceStep step);

// What the day grid script found on the page (it answers "grid", "page" or "").
enum class LivePreviewDay {
  // Nothing drawn yet (an empty body).
  kNothing,
  // The page drew, but no day grid the script knows.
  kPage,
  // The day grid drew, and the script scrolled it to the current hour.
  kGrid,
};
LivePreviewDay LivePreviewDayOf(std::string_view answer);

// The readiness checks for one page's current document. A new document starts them over (Restart()). The day
// grid makes the page ready at once; a page drawn without one only once it has been loaded for
// kLivePreviewFallbackChecks checks. Ready that way, the checks keep running until the grid draws or
// kLivePreviewMaxChecks: Google drawing the grid late on a slow connection scrolls it to the
// current hour while the card is open, never leaving it at midnight.
class LivePreviewReadiness {
 public:
  struct Step {
    // Run the day grid script (it scrolls to the current hour and answers what drew).
    bool ask = false;
    // The checks ran out (the page not ready, or ready through the fallback without the grid).
    bool stop = false;
  };

  // Not ready, checking from the start.
  void Restart();
  // Not ready and not checking: a dead renderer.
  void Reset() { *this = LivePreviewReadiness(); }
  // One check; `loading` is the page's IsLoading(), `document_ok` LivePreviewDocumentOk().
  Step Check(bool loading, bool document_ok);
  // The day grid script answered; returns whether the page is now ready (on a document that may show), or, ready
  // through the fallback, whether the grid drew now.
  bool OnDay(LivePreviewDay day, bool document_ok);
  // The day grid script answered on a ready page outside the checks (a show's retrim, a recheck while the card is
  // open): a page ready only through the fallback whose grid drew now becomes ready by its grid, and its checks end.
  // Returns whether it did.
  bool OnLateGrid(LivePreviewDay day, bool document_ok);
  // Ready through the fallback, its checks over and its grid not drawn: while the card shows it, the script runs
  // again every kLivePreviewRecheckEvery (OnLateGrid()).
  bool Rechecks() const { return ready_ && !grid_ && !checking_; }
  // Whether a ready page still shows after the script answered `day` again before a show: a page made ready by its
  // grid needs the grid (Calendar redrawing it hides the page until the checks find it again), one shown by the
  // fallback needs only to be drawn.
  bool Keeps(LivePreviewDay day) const;
  bool ready() const { return ready_; }
  bool checking() const { return checking_; }
  // The checks ended before the page was ready: their budget ran out, or a loaded document may not show
  // (a sign-in or error page), which gives up at its first check after it loaded (the sign-in redirect or the
  // error page is known at once, never after 5 s). It holds through later checks (Restart()) until the page is ready,
  // so a page that gave up keeps the plain card while it tries again.
  bool gave_up() const { return gave_up_; }
  // Ready because the day grid drew (the script found it and scrolled it), not only through the fallback.
  bool grid() const { return ready_ && grid_; }

 private:
  // Checks on the loaded document, and checks while it was still loading.
  int checks_ = 0;
  int loading_checks_ = 0;
  bool asking_ = false;
  bool checking_ = false;
  bool ready_ = false;
  bool grid_ = false;
  bool gave_up_ = false;
};

// Where a pinned Calendar row reads its next event ("Event at 4:30 PM"). From its own tab while
// that tab is awake (once it has loaded Calendar; nothing while it is on another site). While the tab loads Calendar
// (a sleeping row waking) the row keeps the line it showed and reads nothing. From the card's companion page for its
// account only while the tab sleeps (no page, or discarded), and only once the companion's day grid drew: a page shown
// through the fallback is Google's day view in a shape the scripts do not know, so it never gives or takes away the
// row's line.
enum class CalendarLineSource {
  kNone,
  kTab,
  kCompanion,
  // Keep the last line, read nothing.
  kKeep,
};
struct CalendarLineInputs {
  // The row has a live, undiscarded tab.
  bool tab_awake = false;
  // That tab has loaded a Calendar document (https://calendar.google.com, not loading).
  bool tab_on_calendar = false;
  // That tab is loading a Calendar URL (its visible URL is on https://calendar.google.com).
  bool tab_loading_calendar = false;
  // The account's companion page is ready on today's document because its day grid drew
  // (LivePreviewReadiness::grid()).
  bool companion_grid = false;
};
CalendarLineSource CalendarLineSourceOf(const CalendarLineInputs& inputs);

// A Calendar row's next event, and whether the card's day view has anything left today. Runs in an
// isolated world on a calendar.google.com page, so the page's scripts never see it. Each event chip
// ([data-eventchip]) starts with its time ("4:30pm", "4:30 – 5pm", "16:30"); the earliest one at or after now is
// the next event. A chip whose text names another date ("November 11, 2026", a week view's other days) is skipped,
// so only today's events count. An event that started before now and ends after it (its chip names the
// end, "4:30pm to 5pm") is in progress and wins, the latest started first. Returns
// "Event began 73m ago", "Event at 4:30 PM", or "" when the page shows none. Caps the chips and the text it reads.
inline constexpr char16_t kCalendarNextEventScript[] = uR"JS((() => {
  const now = new Date();
  const nowMin = now.getHours() * 60 + now.getMinutes();
  const months = ['January', 'February', 'March', 'April', 'May', 'June', 'July', 'August', 'September', 'October',
    'November', 'December'];
  const today = months[now.getMonth()] + ' ' + now.getDate() + ', ' + now.getFullYear();
  const dated = new RegExp('\\b(' + months.join('|') + ') \\d{1,2}, \\d{4}\\b', 'g');
  let best = -1;
  let began = -1;
  for (const chip of Array.from(document.querySelectorAll('[data-eventchip], [data-eventid]')).slice(0, 300)) {
    if (chip.parentElement && chip.parentElement.closest('[data-eventchip], [data-eventid]')) continue;
    const text = String(chip.textContent || '').slice(0, 300);
    const dates = text.match(dated);
    if (dates && !dates.includes(today)) continue;
    const m = /(?<!\d)(\d{1,2})(?::([0-5]\d))?\s*([ap]m)\b|(?<!\d)(\d{1,2}):([0-5]\d)(?!\d)/i.exec(text);
    if (!m) continue;
    let h = Number(m[1] ?? m[4]);
    const min = Number(m[2] ?? m[5] ?? 0);
    const later = /\d\s*([ap]m)\b/i.exec(text.slice(m.index));
    const half = String(m[3] ?? (later ? later[1] : '')).toLowerCase();
    if (half) {
      if (h < 1 || h > 12) continue;
      h = (h % 12) + (half === 'pm' ? 12 : 0);
    }
    if (h > 23) continue;
    const at = h * 60 + min;
    if (at >= nowMin && (best < 0 || at < best)) best = at;
    if (at >= nowMin) continue;
    // The end right after the start ("4:30pm to 5pm", "4:30 – 5pm", "16:30 – 17:30"); one before the start runs
    // past midnight.
    const rest = text.slice(m.index + m[0].length);
    const e = /^\s*(?:[\u2013\u2014-]|to)\s*(\d{1,2})(?::([0-5]\d))?\s*([ap]m)?\b/i.exec(rest);
    if (!e) continue;
    let eh = Number(e[1]);
    const endHalf = String(e[3] ?? half).toLowerCase();
    if (endHalf) {
      if (eh < 1 || eh > 12) continue;
      eh = (eh % 12) + (endHalf === 'pm' ? 12 : 0);
    }
    if (eh > 23) continue;
    const end = eh * 60 + Number(e[2] ?? 0);
    if ((end < at || nowMin < end) && at > began) began = at;
  }
  if (began >= 0) return 'Event began ' + (nowMin - began) + 'm ago';
  if (best < 0) return '';
  const h = Math.floor(best / 60);
  return 'Event at ' + (((h + 11) % 12) + 1) + ':' + String(best % 60).padStart(2, '0') + (h < 12 ? ' AM' : ' PM');
})())JS";

// Today's events for the Calendar card, which Rio draws itself (Google's companion page draws nothing as
// a top-level page). Runs in an isolated world on the account's hidden day page (LivePreviewUrl(), /r/day), whose
// chips are all today's. Each event chip ([data-eventchip], [data-eventid], the outermost) carries Google's hidden
// description first ("12pm to 1pm, Title, Organizer, Accepted, Room, November 19, 2026"), then the visible title and
// time. Its start and end are the first time range in its text: "4pm", "4:30pm", "4:30 p.m.", "16:30", a bare hour a
// range finishes ("10 - 11am" with an en dash), joined by a dash or one short word ("to", "bis", "a"); 12-hour times
// need am or pm, before it or after ("3:00 p. m.", "오후 3:00", "午後3時", "下午3点"), 24-hour times their minutes or
// an hour word ("15시"). An end before the start runs past midnight (1440); a start with no end lasts 30 minutes. A chip
// with no time is an all-day event. A chip that names other dates is an event over several days: today's part runs
// from midnight when it began earlier and to midnight when it ends later, all day when both, and a chip of another
// day is skipped. "Today" is the account's (the zone kLivePreviewDayScript left from Google's now line), else the
// Mac's. A page that shows another day than today (the date kLivePreviewDayScript left when it first drew, past the
// account's midnight since), or whose every chip was another day's, answers stale with no events. The
// title is the first visible leaf that is not only a time, less a time Google adds after a comma
// ("Standup, 9am"); with none, the description's part after its times and dates. Answers {events, offset}: events a
// list of {start, end, title, allDay} (minutes from midnight), all-day first, then by start, for ParseCalendarDay()
// (clu_live_feed.h), offset the account's zone in minutes from the Mac's, or null, and stale. Caps the chips, leaves
// and text it reads.
inline constexpr char16_t kCalendarDayEventsScript[] = uR"JS((() => {
  // The account's clock. kLivePreviewDayScript leaves the account's zone (minutes from the Mac's, found
  // from Google's now line) in this isolated world; without it the Mac's clock stands in.
  const offset = Number.isInteger(window.__cluZoneOffset) ? window.__cluZoneOffset : null;
  const now = new Date(Date.now() + (offset || 0) * 60000);
  const today = new Date(now.getFullYear(), now.getMonth(), now.getDate()).getTime();
  const months = ['January', 'February', 'March', 'April', 'May', 'June', 'July', 'August', 'September', 'October',
    'November', 'December'];
  const dated = new RegExp('\\b(' + months.join('|') + ') (\\d{1,2}), (\\d{4})\\b', 'g');
  const dayOf = (m) => new Date(Number(m[3]), months.indexOf(m[1]), Number(m[2])).getTime();
  // A time: its hour, minutes after a colon or an hour word (Korean, Japanese, Chinese), and its half: am or pm after
  // it ("4pm", "4:30 p.m.", Spanish "3:00 p. m.") or a day-half word before it ("오후 3:00", "午後3時", "下午3点").
  const halves = { '오전': 'a', '午前': 'a', '上午': 'a', '오후': 'p', '午後': 'p', '下午': 'p' };
  const T = /(?<![\d:])(?:(오전|오후|午前|午後|上午|下午)\s*)?(\d{1,2})(?::([0-5]\d)|\s*(시|時|点)(?:\s*([0-5]?\d)\s*(?:분|分))?)?(?:\s*([ap])\.?\s?m\b\.?)?(?![\d:])/giu;
  const tokens = (text) => [...text.matchAll(T)].slice(0, 24).map((m) => ({
    h: Number(m[2]), min: m[3] !== undefined ? Number(m[3]) : m[5] !== undefined ? Number(m[5]) : m[4] ? 0 : -1,
    half: String(m[6] || halves[m[1]] || '').toLowerCase(), from: m.index, to: m.index + m[0].length }));
  const timed = (t) => t.min >= 0 || t.half !== '';
  const minute = (t, half) => {
    let h = t.h;
    if (half) {
      if (h < 1 || h > 12) return -1;
      h = (h % 12) + (half === 'p' ? 12 : 0);
    } else if (t.min < 0 || h > 24) {
      return -1;
    }
    const at = h * 60 + Math.max(t.min, 0);
    return at > 1440 ? -1 : at;
  };
  const joins = (gap) => /^\s*(?:[–—~～-]|[^\s\d,;:()]{1,5})\s*$/u.test(gap);
  const span = (text) => {
    const ts = tokens(text);
    for (let i = 0; i < ts.length; i++) {
      const a = ts[i];
      const next = ts[i + 1];
      const b = next && timed(next) && joins(text.slice(a.to, next.from)) ? next : null;
      if (!timed(a) && !b) continue;
      const start = minute(a, a.half || (b ? b.half : ''));
      if (start < 0 || start >= 1440) continue;
      let end = b ? minute(b, b.half || a.half) : -1;
      if (end < 0) end = Math.min(start + 30, 1440);
      else if (end <= start) end = 1440;
      return { start, end, allDay: false };
    }
    return null;
  };
  // An event over several days names its first and last dates, each with its time ("November 18, 2026
  // at 10pm to November 19, 2026 at 2am"). Today's part starts at midnight when it began on an earlier date and ends
  // at midnight when it ends on a later one; one that covers the whole day is all day. One not on today is skipped.
  const when = (text) => {
    const ds = [...text.matchAll(dated)].slice(0, 8);
    if (ds.every((d) => dayOf(d) === today)) return span(text.replace(dated, ' '));
    const first = dayOf(ds[0]);
    const last = dayOf(ds[ds.length - 1]);
    if (first > today || last < today) return { skip: true };
    const timeAfter = (i) => {
      const rest = text.slice(ds[i].index + ds[i][0].length, i + 1 < ds.length ? ds[i + 1].index : text.length);
      const t = tokens(rest).find(timed);
      return t ? minute(t, t.half) : -1;
    };
    const start = first < today ? 0 : Math.max(timeAfter(0), 0);
    let end = last > today ? 1440 : ds.length > 1 ? timeAfter(ds.length - 1) : -1;
    if (end <= start) end = 1440;
    return { start, end, allDay: start === 0 && end === 1440, dated: true };
  };
  const timeOnly = (s) => tokens(s).some(timed) && s.replace(T, '').replace(/[\s–—~～-]+/gu, '').length <= 5;
  const clean = (s) => String(s || '').replace(/\s+/g, ' ').trim();
  const titleOf = (chip, text, multiDay) => {
    const leaves = [];
    for (const el of chip.querySelectorAll('*')) {
      if (leaves.length >= 24) break;
      if (el.childElementCount) continue;
      const t = clean(el.textContent).slice(0, 400);
      if (t) leaves.push(t);
    }
    if (!leaves.length) leaves.push(text);
    let longest = 0;
    leaves.forEach((t, i) => { if (t.length > leaves[longest].length) longest = i; });
    const trim = (parts) => {
      while (parts.length && timeOnly(parts[0])) parts.shift();
      while (parts.length && timeOnly(parts[parts.length - 1])) parts.pop();
      return parts;
    };
    for (let i = 0; i < leaves.length; i++) {
      if (i === longest && leaves.length > 1) continue;
      const parts = trim(leaves[i].split(', '));
      if (parts.length && i !== longest) return parts.join(', ');
    }
    const parts = leaves[longest].split(', ');
    // A multi-day event's description starts with its dates and times: the title is the part after them.
    let from = 0;
    for (let i = 0; multiDay && i < Math.min(parts.length, 6); i++) {
      if (new RegExp('\\b(' + months.join('|') + ')\\b').test(parts[i]) || /^\d{4}\b/.test(parts[i]) ||
          tokens(parts[i]).some(timed)) from = i + 1;
    }
    return trim(parts.slice(from))[0] || '';
  };
  const seen = new Set();
  const events = [];
  let skipped = 0;
  for (const chip of Array.from(document.querySelectorAll('[data-eventchip], [data-eventid]')).slice(0, 300)) {
    if (chip.parentElement && chip.parentElement.closest('[data-eventchip], [data-eventid]')) continue;
    const text = clean(chip.textContent).slice(0, 400);
    if (!text) continue;
    const at = when(text);
    if (at && at.skip) {
      skipped++;
      continue;
    }
    const event = { start: at ? at.start : 0, end: at ? at.end : 1440,
      title: titleOf(chip, text, !!(at && at.dated)).slice(0, 120), allDay: !at || at.allDay };
    const id = (chip.getAttribute('data-eventid') || text) + ' ' + event.start;
    if (seen.has(id)) continue;
    seen.add(id);
    events.push(event);
  }
  events.sort((a, b) => (b.allDay - a.allDay) || (a.start - b.start) || (a.end - b.end));
  // By the account's clock, the page still shows the day it drew after the account's midnight passed
  // (the browser reloads it at the Mac's), or all it shows is another day's: no day at all, never an empty one.
  const shown = window.__cluPageDay;
  const stale = (offset !== null && Number.isFinite(shown) && shown !== today) || (!events.length && skipped > 0);
  return { events: stale ? [] : events.slice(0, 40), offset, stale };
})())JS";

// How far the page a row's line is read from has come. A Calendar tab draws its event chips a while
// after it loads, so until the page has given a line, or its retry window (60 s from its commit) ended, a read that
// finds no event keeps the row's line (a waking row keeps the line its companion gave) and the page is read again
// every 5 s. The companion is read only once its day grid drew, so its answer stands at once.
struct CalendarReadState {
  // This page gave a line ("Event at ...") since it committed.
  bool answered = false;
  // Its retry window ended.
  bool window_over = false;
  // Its events are known drawn: the companion page, ready by its day grid.
  bool drawn = false;
};
// Whether the page's answers stand: a read that finds no event clears the row's line.
bool CalendarReadSettled(const CalendarReadState& state);
// How soon the page is read again: every 30 s once it gave a line or its retry window ended, else every 5 s. Only
// the page's own answers count here, never `drawn`: Google may draw the companion's chips a while after its day
// grid.
inline constexpr base::TimeDelta kCalendarReadInterval = base::Seconds(30);
inline constexpr base::TimeDelta kCalendarRetryInterval = base::Seconds(5);
base::TimeDelta CalendarReadInterval(const CalendarReadState& state);

// Each pinned Calendar row's line, the page it reads now (the navigation id of its line source's
// document, so a reload is a new page) and the page that last gave it a line. Pure, so clu_unittests covers the rules; one per window
// (CluWindowState).
class CalendarLines {
 public:
  CalendarLines();
  CalendarLines(const CalendarLines&) = delete;
  CalendarLines& operator=(const CalendarLines&) = delete;
  ~CalendarLines();

  // The row reads `page` now (CalendarLineSource::kTab or kCompanion).
  void Read(const std::string& row, int64_t page);
  // The row keeps its line and reads nothing (CalendarLineSource::kKeep): an answer still on its way is dropped.
  void Keep(const std::string& row);
  // The row reads nothing (CalendarLineSource::kNone): its line goes for good, so a line the row hid never shows
  // again, and an answer still on its way is dropped.
  void Forget(const std::string& row) { rows_.erase(row); }
  // A new day: every row forgets its line and the page that gave it.
  void Clear() { rows_.clear(); }
  // The next event script answered `line` ("" for none) on `page`, read with `settled` (CalendarReadSettled()). An
  // answer from a page the row no longer reads is dropped; an empty one clears the line only once settled. Returns
  // whether the row's line changed.
  bool OnAnswer(const std::string& row,
                int64_t page,
                bool settled,
                std::string line);
  // Whether `page` gave the row a line (CalendarReadState::answered).
  bool Answered(const std::string& row, int64_t page) const;
  // The row's line, empty for none.
  std::string Line(const std::string& row) const;

 private:
  struct Row {
    std::optional<int64_t> reading;
    std::optional<int64_t> answered;
    std::string line;
  };
  std::map<std::string, Row> rows_;
};

}  // namespace clu

#endif  // CLU_BROWSER_UI_VIEWS_FRAME_CLU_LIVE_PREVIEW_H_
