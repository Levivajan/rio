// @vitest-environment jsdom
// The pinned Calendar row's second line, as the browser runs it. The script lives as a raw string in Clu's
// C++; this reads it from there and runs it on a page shaped like Google Calendar's (event chips with their hidden
// "4:30pm to 5pm, ..., November 12, 2026" text). The card's day grid script runs in calendar-companion.test.ts.
import { readFileSync } from 'node:fs'
import { join } from 'node:path'
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest'
import { safeIconSrc } from '../../src/renderer/common/favicon'

const root = join(import.meta.dirname, '..', '..')

function rawScript(file: string, name: string): string {
  const source = readFileSync(join(root, file), 'utf8')
  const start = source.indexOf(`${name}[] = uR"JS(`)
  if (start < 0) throw new Error(`${name} not found in ${file}`)
  const body = source.slice(start + `${name}[] = uR"JS(`.length)
  return body.slice(0, body.indexOf(')JS"'))
}

const nextEvent = rawScript('chromium/clu/browser/ui/views/frame/clu_live_preview.h', 'kCalendarNextEventScript')
const run = (script: string): unknown => (0, eval)(script)

function chips(...texts: string[]): void {
  document.body.innerHTML = ''
  for (const text of texts) {
    const chip = document.createElement('div')
    chip.setAttribute('data-eventchip', '')
    chip.setAttribute('data-eventid', 'e')
    chip.textContent = text
    document.body.append(chip)
  }
}

describe('the pinned Calendar row second line', () => {
  beforeEach(() => {
    vi.useFakeTimers()
    vi.setSystemTime(new Date(2026, 10, 12, 11, 34))
  })
  afterEach(() => {
    vi.useRealTimers()
  })

  it("shows today's next event as the designed row does", () => {
    chips(
      '9am to 10am, Standup, Ada, Accepted, November 12, 2026',
      '4:30pm to 5pm, Review, Ada, Accepted, November 12, 2026',
      '1pm to 2pm, Lunch, Ada, Accepted, November 12, 2026'
    )
    expect(run(nextEvent)).toBe('Event at 1:00 PM')
  })

  it("skips a week view's other days and reads the day view's chips without a date", () => {
    chips('12pm to 1pm, Yesterday, November 11, 2026', '4:30 – 5pm, Review, November 12, 2026', '2pm, Tomorrow, November 13, 2026')
    expect(run(nextEvent)).toBe('Event at 4:30 PM')
    chips('16:30 Review')
    expect(run(nextEvent)).toBe('Event at 4:30 PM')
  })

  it('shows nothing when no event is left today, and for junk chips', () => {
    chips('9am to 10am, Standup, November 12, 2026', '5pm, Tomorrow, November 13, 2026')
    expect(run(nextEvent)).toBe('')
    chips('', 'no time here', `${'x'.repeat(5000)} 99:99`, '13pm')
    expect(run(nextEvent)).toBe('')
    document.body.innerHTML = ''
    expect(run(nextEvent)).toBe('')
  })

  // The row reads "Event began 73m ago" during a meeting.
  it('shows an event in progress as "Event began Nm ago", before the next one', () => {
    chips('10:21am to 12pm, Board, Ada, Accepted, November 12, 2026', '1pm to 2pm, Lunch, November 12, 2026')
    expect(run(nextEvent)).toBe('Event began 73m ago')
    chips('11:00 – 11:45am, Sync', '10:30 – 12:00, Workshop', '16:30 – 17:30 Review')
    expect(run(nextEvent)).toBe('Event began 34m ago')
    // An evening event that runs past midnight is still on.
    vi.setSystemTime(new Date(2026, 10, 12, 23, 40))
    chips('11pm to 12:30am, Launch, November 12, 2026')
    expect(run(nextEvent)).toBe('Event began 40m ago')
  })

  it('keeps "Event at" for an event that ended, one starting this minute, and a start with no end', () => {
    chips('10am to 11:34am, Done, November 12, 2026', '4:30pm to 5pm, Review, November 12, 2026')
    expect(run(nextEvent)).toBe('Event at 4:30 PM')
    chips('11:34am to 12pm, Now')
    expect(run(nextEvent)).toBe('Event at 11:34 AM')
    chips('9am, Started, November 12, 2026', '2pm, Later')
    expect(run(nextEvent)).toBe('Event at 2:00 PM')
    chips('10am to 10am, Empty', '9am to 13pm, Junk end', '9:00 – 99:00 Junk')
    expect(run(nextEvent)).toBe('')
  })

  it('counts a chip nested in another chip once, by the outer one', () => {
    document.body.innerHTML =
      '<div data-eventid="a">4:30pm to 5pm, Review, November 12, 2026<span data-eventchip="">3pm</span></div>'
    expect(run(nextEvent)).toBe('Event at 4:30 PM')
  })
})

describe("the Calendar row's icon", () => {
  it("passes the live tab's icon as a data: image, up to the largest one the browser sends (64 x 64)", () => {
    const largest = `data:image/png;base64,${'A'.repeat(Math.ceil((64 * 64 * 4 + 1024) / 3) * 4)}`
    expect(safeIconSrc(largest)).toBe(largest)
  })
})
