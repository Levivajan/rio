// The Calendar card is Rio's own day view, filled from today's events on the account's hidden Google
// Calendar day page (/calendar/u/N/r/day). The browser runs kCalendarDayEventsScript there, a raw string in Rio's C++.
// This runs it, read from the C++, on the day page the browser tests serve (kCalendarDayFixture: Google's day view
// markup, sanitized, with made-up events) and on single chips, in headless Chromium at a desktop size, with the clock
// at 11:36 on 2026-11-19. It also checks that the day grid check the hidden page must pass before it is read finds
// the grid there, and that the row's next event reads the same page.
import { readFileSync } from 'node:fs'
import { join } from 'node:path'
import { chromium, type Browser, type Page } from '@playwright/test'
import { afterAll, beforeAll, describe, expect, it } from 'vitest'

const root = join(import.meta.dirname, '..', '..')

function raw(file: string, name: string, open: string, close: string): string {
  const source = readFileSync(join(root, file), 'utf8')
  const start = source.indexOf(`${name}[] = ${open}`)
  if (start < 0) throw new Error(`${name} not found in ${file}`)
  const body = source.slice(start + `${name}[] = ${open}`.length)
  return body.slice(0, body.indexOf(close))
}

const dayEvents = raw('chromium/clu/browser/ui/views/frame/clu_live_preview.h', 'kCalendarDayEventsScript', 'uR"JS(', ')JS"')
const nextEvent = raw('chromium/clu/browser/ui/views/frame/clu_live_preview.h', 'kCalendarNextEventScript', 'uR"JS(', ')JS"')
const nothingLeft = raw('chromium/clu/browser/ui/views/frame/clu_live_preview.h', 'kLivePreviewNothingLeft', '"', '"')
const dayGrid = `((nothingLeft) => ${raw('chromium/clu/browser/ui/views/frame/clu_shell.cc', 'kLivePreviewDayScript', 'uR"JS(', ')JS"')})(${JSON.stringify(nothingLeft)})`
const fixture = raw('chromium/clu/browser/ui/webui/clu_tabs_browsertest.cc', 'kCalendarDayFixture', 'R"HTML(', ')HTML"')

interface DayEvent { start: number; end: number; title: string; allDay: boolean }
interface DayAnswer { events: DayEvent[]; offset: number | null; stale: boolean }

let browser: Browser
let page: Page

async function open(time: Date, attrs = 'lang="en"'): Promise<void> {
  page = await browser.newPage({ viewport: { width: 1024, height: 768 } })
  await page.clock.setFixedTime(time)
  await page.setContent(fixture.replace('<html lang="en">', `<html ${attrs}>`))
}

// One chip (or any markup) on an otherwise empty page.
async function chips(html: string): Promise<DayEvent[]> {
  await page.setContent(`<!doctype html><body>${html}</body>`)
  return eventsOnPage()
}

// The day events script's events on the page.
async function eventsOnPage(): Promise<DayEvent[]> {
  return ((await page.evaluate(dayEvents)) as DayAnswer).events
}

beforeAll(async () => {
  browser = await chromium.launch({ headless: true })
})
afterAll(async () => {
  await browser.close()
})

describe("the Calendar card's day events", () => {
  it("lists today's events from Google's day view markup, all-day first, with their times and titles", async () => {
    await open(new Date(2026, 10, 19, 11, 36))
    // Before the grid and chips draw (400 ms after the load): nothing to read, and no grid yet.
    expect(await eventsOnPage()).toEqual([])
    await expect.poll(() => page.evaluate(dayGrid), { timeout: 5000 }).toBe('grid')
    await expect.poll(() => eventsOnPage(), { timeout: 5000 }).not.toEqual([])
    const read = await eventsOnPage()
    expect(read).toEqual([
      { start: 0, end: 1440, title: 'Team offsite', allDay: true },
      { start: 9 * 60, end: 10 * 60, title: 'Breakfast, with the team', allDay: false },
      { start: 12 * 60, end: 12 * 60 + 30, title: 'Review', allDay: false },
      { start: 12 * 60, end: 13 * 60, title: 'Executive sync', allDay: false },
      { start: 14 * 60 + 30, end: 14 * 60 + 45, title: 'Standup', allDay: false }
    ])
    expect(read).toEqual(await page.evaluate(() => (window as unknown as { expectedEvents: unknown }).expectedEvents))
    // The row's line reads the same page: the next event.
    expect(await page.evaluate(nextEvent)).toBe('Event at 12:00 PM')
    expect(await page.evaluate(() => (window as unknown as { expectedLine: unknown }).expectedLine)).toBe('Event at 12:00 PM')
    await page.close()
  })

  for (const [lang, what] of [['en-GB', '24-hour times'], ['de', 'German, "bis" and 24-hour times']] as const) {
    it(`reads ${what}`, async () => {
      await open(new Date(2026, 10, 19, 21, 10), `lang="${lang}"`)
      await expect.poll(() => page.evaluate(dayGrid), { timeout: 5000 }).toBe('grid')
      await expect.poll(() => eventsOnPage(), { timeout: 5000 }).not.toEqual([])
      const read = await eventsOnPage()
      // At 21:10 the events after midnight are left out: the offsite, breakfast at 19:00, the sync and review at 22:00.
      expect(read).toEqual([
        { start: 0, end: 1440, title: 'Team offsite', allDay: true },
        { start: 19 * 60, end: 20 * 60, title: 'Breakfast, with the team', allDay: false },
        { start: 22 * 60, end: 22 * 60 + 30, title: 'Review', allDay: false },
        { start: 22 * 60, end: 23 * 60, title: 'Executive sync', allDay: false }
      ])
      expect(read).toEqual(await page.evaluate(() => (window as unknown as { expectedEvents: unknown }).expectedEvents))
      await page.close()
    })
  }

  it('answers an empty list for a clear day, a page with no chips, and chips drawn late', async () => {
    await open(new Date(2026, 10, 19, 23, 28), 'lang="en" data-empty="1"')
    await expect.poll(() => page.evaluate(dayGrid), { timeout: 5000 }).toBe('grid')
    expect(await eventsOnPage()).toEqual([])
    expect(await page.evaluate(nextEvent)).toBe('')
    await page.close()
    // The grid first, the chips 1.5 s later, as Google may draw them: an empty answer until then.
    await open(new Date(2026, 10, 19, 11, 36), 'lang="en" data-late="1500"')
    await expect.poll(() => page.evaluate(dayGrid), { timeout: 5000 }).toBe('grid')
    expect(await eventsOnPage()).toEqual([])
    await expect.poll(async () => (await eventsOnPage()).length, { timeout: 5000 }).toBe(5)
    expect(await chips('<main><h1>Sign in</h1><p>12pm to 1pm</p></main>')).toEqual([])
    await page.close()
  })

  it('reads every time Google writes, and the title apart from it', async () => {
    page = await browser.newPage()
    await page.clock.setFixedTime(new Date(2026, 10, 19, 11, 36))
    const one = (desc: string, visible = '') =>
      `<div role="button" data-eventchip="" data-eventid="x"><div class="XuJrye">${desc}</div><div aria-hidden="true">${visible}</div></div>`
    const cases: [string, string, Partial<DayEvent>][] = [
      ['4pm to 5pm, Call, Me, Accepted, November 19, 2026', '<div>Call</div><div>4 \u2013 5pm</div>', { start: 960, end: 1020, title: 'Call' }],
      ['10am to 1:30pm, Workshop', '<div>Workshop</div><div>10am \u2013 1:30pm</div>', { start: 600, end: 810, title: 'Workshop' }],
      // Only the visible part, a bare hour the range's am or pm finishes.
      ['', '<div>Standup</div><div>10 \u2013 11am</div>', { start: 600, end: 660, title: 'Standup' }],
      ['4:30 p.m. to 5:15 p.m., Dentist', '', { start: 990, end: 1035, title: 'Dentist' }],
      ['12am to 12:30am, Late', '', { start: 0, end: 30, title: 'Late' }],
      ['12pm to 12:15pm, Lunch', '<div>Lunch, 12pm</div>', { start: 720, end: 735, title: 'Lunch' }],
      ['16:30 to 17:30, Sync', '', { start: 990, end: 1050, title: 'Sync' }],
      ['08:00 \u2013 09:15, Fr\u00fchst\u00fcck', '', { start: 480, end: 555, title: 'Fr\u00fchst\u00fcck' }],
      ['10:00 \u00e0 11:00, R\u00e9union', '<div>R\u00e9union</div>', { start: 600, end: 660, title: 'R\u00e9union' }],
      // Past midnight it ends at the day's end; a start with no end lasts 30 minutes.
      ['11pm to 1am, Deploy', '', { start: 1380, end: 1440, title: 'Deploy' }],
      ['9:15am, Reminder', '', { start: 555, end: 585, title: 'Reminder' }],
      // A title with a time of its own after the event's: the event's.
      ['3pm to 4pm, Prep for 5pm launch', '<div>Prep for 5pm launch</div><div>3 \u2013 4pm</div>', { start: 900, end: 960, title: 'Prep for 5pm launch' }],
      // A day-half word before the time, or "p. m." with a space, is 12-hour, never 24-hour.
      ['\uC624\uD6C4 3:00~\uC624\uD6C4 4:00, \uD68C\uC758', '', { start: 900, end: 960, title: '\uD68C\uC758' }],
      ['\uC624\uD6C4 3\uC2DC, \uC54C\uB9BC', '', { start: 900, end: 930, title: '\uC54C\uB9BC' }],
      ['\u5348\u5F8C3\u6642\uFF5E\u5348\u5F8C4\u664230\u5206, \u4F1A\u8B70', '', { start: 900, end: 990, title: '\u4F1A\u8B70' }],
      ['\u4E0B\u53483\u70B9\u81F3\u4E0B\u53484\u70B9, \u4F1A\u8BAE', '', { start: 900, end: 960, title: '\u4F1A\u8BAE' }],
      ['\u4E0A\u53489:30 - 10:00, \u65E9\u4F1A', '', { start: 570, end: 600, title: '\u65E9\u4F1A' }],
      ['3:00 p. m. a 4:00 p. m., Reuni\u00f3n', '', { start: 900, end: 960, title: 'Reuni\u00f3n' }],
      // An event over several days is today's part: from midnight when it began earlier, to midnight
      // when it ends later, all day when both; the title is the part after its dates and times.
      ['November 18, 2026 at 10pm to November 19, 2026 at 2am, Deploy, Me, Accepted', '', { start: 0, end: 120, title: 'Deploy' }],
      ['November 19, 2026 at 10pm to November 20, 2026 at 1am, Launch', '', { start: 1320, end: 1440, title: 'Launch' }],
      ['November 17, 2026 at 9am to November 21, 2026 at 5pm, Offsite', '<div>Offsite</div>', { start: 0, end: 1440, title: 'Offsite', allDay: true }],
      // No time at all: all day, whatever the language; numbers that are no time stay in the title.
      ['Ganzt\u00e4gig, Q4 2026 Planung', '<span>Q4 2026 Planung</span>', { start: 0, end: 1440, title: 'Q4 2026 Planung', allDay: true }]
    ]
    for (const [desc, visible, want] of cases) {
      expect(await chips(one(desc, visible)), desc).toEqual([{ start: 0, end: 1440, allDay: false, title: '', ...want }])
    }
    // A chip all on another day is not today's.
    expect(await chips(one('November 20, 2026 at 9am to November 20, 2026 at 10am, Tomorrow'))).toEqual([])
    expect(await chips(one('November 16, 2026 at 9am to November 18, 2026 at 10am, Gone'))).toEqual([])
    await page.close()
  })

  // "today" and the clock are the account's when the day grid script found its zone from Google's now
  // line (it leaves it in the isolated world), else the Mac's.
  it("reads the account's day and answers its zone", async () => {
    page = await browser.newPage()
    // The Mac just past midnight on the 20th; the account three hours behind, still on the 19th.
    await page.clock.setFixedTime(new Date(2026, 10, 20, 1, 0))
    const chip = '<div data-eventchip="" data-eventid="x"><div>November 19, 2026 at 10pm to November 20, 2026 at 1am, Late</div></div>'
    await page.setContent(`<!doctype html><body>${chip}</body>`)
    // On the Mac's day it is the event's last hour; on the account's, its first two.
    expect(await page.evaluate(dayEvents)).toEqual({ events: [{ start: 0, end: 60, title: 'Late', allDay: false }], offset: null, stale: false })
    await page.evaluate(() => { (window as unknown as { __cluZoneOffset: number }).__cluZoneOffset = -180 })
    expect(await page.evaluate(dayEvents)).toEqual({ events: [{ start: 1320, end: 1440, title: 'Late', allDay: false }], offset: -180, stale: false })
    await page.close()
  })

  // The Mac in London, the account in New York. The page drew New York's 18th at the Mac's midnight;
  // at 05:00 London New York reaches the 19th, and the page is stale, never an empty day. A page all of whose chips
  // are another day's is stale too.
  it("answers stale for a page past the account's midnight, never an empty day", async () => {
    page = await browser.newPage()
    await page.clock.setFixedTime(new Date(2026, 10, 19, 5, 30))
    const chip = (date: string) =>
      `<div data-eventchip="" data-eventid="x"><div>4pm to 5pm, Call, Me, Accepted, ${date}</div></div>`
    const answer = async (html: string, offset: number | null, drew: Date | null) => {
      await page.setContent(`<!doctype html><body>${html}</body>`)
      await page.evaluate(([o, d]) => {
        const w = window as unknown as { __cluZoneOffset?: number; __cluPageDay?: number }
        // setContent keeps the window, so each case sets both.
        w.__cluZoneOffset = o ?? undefined
        w.__cluPageDay = d ?? undefined
      }, [offset, drew ? drew.getTime() : null] as const)
      return (await page.evaluate(dayEvents)) as DayAnswer
    }
    const call = { start: 960, end: 1020, title: 'Call', allDay: false }
    // New York's 19th has begun (00:30): the page that drew the 18th is stale, with or without chips.
    expect(await answer(chip('November 18, 2026'), -300, new Date(2026, 10, 18))).toEqual({ events: [], offset: -300, stale: true })
    expect(await answer('', -300, new Date(2026, 10, 18))).toEqual({ events: [], offset: -300, stale: true })
    // The page that drew the 19th is today's.
    expect(await answer(chip('November 19, 2026'), -300, new Date(2026, 10, 19))).toEqual({ events: [call], offset: -300, stale: false })
    expect(await answer('', -300, new Date(2026, 10, 19))).toEqual({ events: [], offset: -300, stale: false })
    // An hour earlier New York is still on the 18th, which the page shows.
    await page.clock.setFixedTime(new Date(2026, 10, 19, 4, 30))
    expect(await answer(chip('November 18, 2026'), -300, new Date(2026, 10, 18))).toEqual({ events: [call], offset: -300, stale: false })
    // No zone known: every chip another day's is stale; a page with no dates is not.
    await page.clock.setFixedTime(new Date(2026, 10, 19, 5, 30))
    expect(await answer(chip('November 18, 2026') + chip('November 18, 2026').replace('"x"', '"y"'), null, null)).toEqual({ events: [], offset: null, stale: true })
    expect(await answer('<div data-eventchip="" data-eventid="x"><div>4pm to 5pm, Call</div></div>', null, new Date(2026, 10, 18))).toEqual({ events: [call], offset: null, stale: false })
    await page.close()
  })

  it('keeps overlapping events, drops nested and repeated chips, and caps what it reads', async () => {
    page = await browser.newPage()
    const chip = (id: string, desc: string, inner = '') =>
      `<div data-eventchip="" data-eventid="${id}"><div class="XuJrye">${desc}</div>${inner}</div>`
    const read = await chips(
      chip('a', '1pm to 3pm, Long') +
      chip('b', '2pm to 2:30pm, Inside', chip('nested', '9pm to 10pm, Not an event')) +
      chip('b', '2pm to 2:30pm, Inside') +
      chip('c', '1pm to 2pm, Same start')
    )
    expect(read).toEqual([
      { start: 780, end: 840, title: 'Same start', allDay: false },
      { start: 780, end: 900, title: 'Long', allDay: false },
      { start: 840, end: 870, title: 'Inside', allDay: false }
    ])
    const many = await chips(Array.from({ length: 60 }, (_, i) => chip(`m${i}`, `${(i % 12) + 1}pm to ${(i % 12) + 1}:30pm, ${'x'.repeat(300)}`)).join(''))
    expect(many).toHaveLength(40)
    expect(many.every((e) => e.title.length === 120)).toBe(true)
    await page.close()
  })
})
