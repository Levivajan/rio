// The Calendar card is Rio's own day view, drawn from today's events the browser reads on the account's
// hidden day page (kCalendarDayEventsScript, ParseCalendarDay in clu_live_feed.h). The card is
// 240 x 257, hour rows 42 pt apart with the current hour's line
// 20.5 pt below the top and its label ("11 AM") under the line, the red now line with its dot, today's meetings as
// chips from 49 pt, side by side where they overlap. All-day events and "Nothing else today" sit in the band above the
// current hour. Pure, so the layout is tested without a browser.

export interface DayEvent { start: number; end: number; title: string; allDay: boolean }

export const DAY_CARD = { width: 240, height: 257, firstLine: 20.5, hour: 42, rows: 6, chipLeft: 49, chipRight: 5, chipGap: 2, minChip: 15, oneLine: 30, maxEvents: 40, maxTitle: 120 } as const

/** The copy when no meeting is left today (none later and none going on). */
export const NOTHING_LEFT = 'Nothing else today'
/** A chip whose event has no title, as Google names it. */
export const NO_TITLE = '(No title)'

/** The events in the card's props as the browser sends them (ParseCalendarDay); junk entries are dropped. */
export function cleanDayEvents(raw: unknown): DayEvent[] {
  if (!Array.isArray(raw)) return []
  const minute = (v: unknown, max: number) => (typeof v === 'number' && Number.isInteger(v) && v >= 0 && v <= max ? v : null)
  const events: DayEvent[] = []
  for (const e of raw.slice(0, DAY_CARD.maxEvents)) {
    if (typeof e !== 'object' || e === null) continue
    const r = e as Record<string, unknown>
    const allDay = r.allDay === true
    const start = minute(r.start, 1439)
    const end = minute(r.end, 1440)
    if (start === null || end === null || end <= start) continue
    events.push({ start: allDay ? 0 : start, end: allDay ? 1440 : end, title: typeof r.title === 'string' ? r.title.slice(0, DAY_CARD.maxTitle) : '', allDay })
  }
  return events
}

const clock = (min: number) => {
  const h = Math.floor(min / 60) % 24
  return `${((h + 11) % 12) + 1}${min % 60 ? `:${String(min % 60).padStart(2, '0')}` : ''}`
}
const half = (min: number) => (min % 1440 < 720 ? 'am' : 'pm')

/** An event's time as Google writes it on its chips, with an en dash: "12 \u2013 1pm", "11am \u2013 12:30pm". */
export function dayRange(start: number, end: number): string {
  return half(start) === half(end) ? `${clock(start)} \u2013 ${clock(end)}${half(end)}` : `${clock(start)}${half(start)} \u2013 ${clock(end)}${half(end)}`
}

/** An hour row's label: "11 AM", "12 PM". */
export function hourLabel(hour: number): string {
  return `${((hour + 11) % 12) + 1} ${hour % 24 < 12 ? 'AM' : 'PM'}`
}

export interface DayChip { title: string; start: number; time: string; top: number; height: number; left: number; width: number; oneLine: boolean }
export interface DayView {
  hours: { hour: number; label: string; top: number }[]
  /** The now line's top. */
  now: number
  chips: DayChip[]
  allDay: string[]
  nothingLeft: boolean
}

/** The account's zone the browser sends with the events (`nowOffset`, minutes from the Mac's clock), else 0. */
export function cleanNowOffset(raw: unknown): number {
  return typeof raw === 'number' && Number.isInteger(raw) && raw >= -1440 && raw <= 1440 ? raw : 0
}

/** The card at `now` (the Mac's clock) in the account's zone, `offset` minutes from it (the events are
 *  the account's, as Google's day page draws them): six hour rows from the current hour (from 6 PM on, 6 PM to 11 PM,
 *  so the evening stays in view), the now line, the chips that show in the card, the all-day titles, and whether
 *  nothing is left today. Overlapping events share their group's width, each in the first column free at its start. */
export function dayView(events: DayEvent[], now: Date, offset = 0): DayView {
  const { firstLine, hour, rows, chipLeft, chipRight, chipGap, minChip, oneLine, width, height } = DAY_CARD
  const nowMin = ((((now.getHours() * 60 + now.getMinutes() + offset) % 1440) + 1440) % 1440)
  const first = Math.min(Math.floor(nowMin / 60), 24 - rows)
  const y = (min: number) => firstLine + ((min - first * 60) * hour) / 60
  const hours = Array.from({ length: rows }, (_, k) => ({ hour: first + k, label: hourLabel(first + k), top: firstLine + k * hour }))
  const timed = events.filter((e) => !e.allDay).sort((a, b) => a.start - b.start || b.end - a.end)
  const chips: DayChip[] = []
  const span = width - chipLeft - chipRight
  // Groups of events that overlap one another, directly or through others.
  const groups: DayEvent[][] = []
  let groupEnd = -1
  for (const e of timed) {
    const last = groups.at(-1)
    const joins = last !== undefined && e.start < groupEnd
    if (joins) last.push(e)
    else groups.push([e])
    groupEnd = joins ? Math.max(groupEnd, e.end) : e.end
  }
  for (const group of groups) {
    const columns: number[] = []
    const placed = group.map((e) => {
      let col = columns.findIndex((busyUntil) => busyUntil <= e.start)
      if (col < 0) col = columns.push(0) - 1
      columns[col] = e.end
      return { e, col }
    })
    for (const { e, col } of placed) {
      const top = y(e.start)
      const tall = Math.max(((e.end - e.start) * hour) / 60 - 1, minChip)
      if (top + tall <= 0 || top >= height) continue
      const w = span / columns.length
      chips.push({ title: e.title, start: e.start, time: dayRange(e.start, e.end), top, height: tall, left: chipLeft + col * w, width: w - chipGap, oneLine: tall < oneLine })
    }
  }
  return {
    hours,
    now: y(nowMin),
    chips,
    allDay: events.filter((e) => e.allDay).map((e) => e.title),
    nothingLeft: !timed.some((e) => e.end > nowMin)
  }
}

/** A one-line chip's text, as Google writes a short event: "Standup, 2:30pm". */
export function oneLineChip(chip: DayChip): string {
  return `${chip.title || NO_TITLE}, ${clock(chip.start)}${half(chip.start)}`
}
