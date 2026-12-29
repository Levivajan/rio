// The Calendar card is Google Calendar's companion day view. The browser runs two scripts
// on it, both raw strings in Clu's C++: the card's day grid check (found by its shape in any language and clock, then
// scrolled so the current hour's label 26 pt below the card's top, its row line 20 pt, the hour read from Google's
// now line in the account's own time zone; "page" for a page drawn without
// one, which the browser shows after its fallback) and the row's next event. This runs them, read from the C++, on
// the companion fixture the browser tests serve (kCalendarCompanionFixture), in headless Chromium at the card's
// 238 x 255 page and 2x, with the clock at 11:36 on 2026-11-13.
import { mkdirSync, readFileSync } from 'node:fs'
import { tmpdir } from 'node:os'
import { join } from 'node:path'
import { chromium, type Browser, type Page } from '@playwright/test'
import { afterAll, beforeAll, describe, expect, it } from 'vitest'

const root = join(import.meta.dirname, '..', '..')
const SHOTS = process.env.CLU_SHOTS_DIR ?? join(tmpdir(), 'rio-shots')

function raw(file: string, name: string, open: string, close: string): string {
  const source = readFileSync(join(root, file), 'utf8')
  const start = source.indexOf(`${name}[] = ${open}`)
  if (start < 0) throw new Error(`${name} not found in ${file}`)
  const body = source.slice(start + `${name}[] = ${open}`.length)
  return body.slice(0, body.indexOf(close))
}

// As LivePreviewDayScript() runs it: with the nothing-left line's copy.
const nothingLeft = raw('chromium/clu/browser/ui/views/frame/clu_live_preview.h', 'kLivePreviewNothingLeft', '"', '"')
const dayGrid = `((nothingLeft) => ${raw('chromium/clu/browser/ui/views/frame/clu_shell.cc', 'kLivePreviewDayScript', 'uR"JS(', ')JS"')})(${JSON.stringify(nothingLeft)})`
const nextEvent = raw('chromium/clu/browser/ui/views/frame/clu_live_preview.h', 'kCalendarNextEventScript', 'uR"JS(', ')JS"')
const fixture = raw('chromium/clu/browser/ui/webui/clu_tabs_browsertest.cc', 'kCalendarCompanionFixture', 'R"HTML(', ')HTML"')

let browser: Browser
let page: Page

// `shift`: the account's own time zone, that many hours from the Mac's, in which Google draws the now line.
async function open(time: Date, lang = 'en', shift = 0, timezoneId?: string): Promise<void> {
  page = await browser.newPage({ viewport: { width: 238, height: 255 }, deviceScaleFactor: 2, timezoneId })
  await page.clock.setFixedTime(time)
  await page.setContent(fixture.replace('<html lang="en">', `<html lang="${lang}" data-shift="${shift}">`))
}

// The top of the label of hour h (the fixture draws hours 1 to 23 in .hour rows, 12 AM unlabeled) and of its row line.
const labelTop = (h: number) => page.evaluate((i) => document.querySelectorAll('.hour')[i]?.querySelector('span')?.getBoundingClientRect().top, h)
const rowTop = (h: number) => page.evaluate((i) => document.querySelectorAll('.hour')[i]?.getBoundingClientRect().top, h)

beforeAll(async () => {
  browser = await chromium.launch({ headless: true })
})
afterAll(async () => {
  await browser.close()
})

describe("the Calendar card's companion day view", () => {
  it('is ready only once the day grid drew, then puts the current hour\'s row 20 pt below the top', async () => {
    await open(new Date(2026, 10, 13, 11, 36))
    // Before the grid draws (400 ms after load) only the gear and + drew: a page, not the day grid.
    expect(await page.evaluate(dayGrid)).toBe('page')
    await expect.poll(() => page.evaluate(dayGrid), { timeout: 5000 }).toBe('grid')
    const at = await page.evaluate(() => {
      const box = (el: Element | null | undefined) => el?.getBoundingClientRect() ?? new DOMRect(Number.NaN, Number.NaN)
      return {
        row: box(document.querySelectorAll('.hour')[11]).top,
        now: box(document.getElementById('now')).top,
        chip: box(document.querySelector('[data-eventchip]')).toJSON() as DOMRect,
        create: box(document.getElementById('create')).toJSON() as DOMRect
      }
    })
    // Expected: the 11 AM line at 41 px of 2x, the now line 36 minutes of a 42 pt hour below it, the 12 PM meetings
    // under it, the gear and + inside the card's bottom right.
    expect(at.row).toBeCloseTo(20, 0)
    expect(at.now).toBeCloseTo(20 + (36 * 42) / 60, 0)
    expect(at.chip.top).toBeCloseTo(20 + 42 + 1, 0)
    expect(at.chip.bottom).toBeLessThan(255)
    expect(at.create.right).toBeLessThanOrEqual(238)
    expect(at.create.bottom).toBeLessThanOrEqual(255)
    const dir = join(SHOTS, 'f-cal-card')
    mkdirSync(dir, { recursive: true })
    await page.screenshot({ path: join(dir, 'companion-fixture-1136.png') })
    // Scrolled away (a page kept since the morning): the next show scrolls it back, the same way.
    await page.evaluate(() => { document.getElementById('grid')?.scrollTo(0, 0) })
    expect(await page.evaluate(dayGrid)).toBe('grid')
    expect(await page.evaluate(() => document.querySelectorAll('.hour')[11]?.getBoundingClientRect().top)).toBeCloseTo(20, 0)
    // The row's second line reads the same page: today's next meeting.
    expect(await page.evaluate(nextEvent)).toBe('Event at 12:00 PM')
    await page.close()
  })

  // The grid is found by its shape, never by English am/pm words.
  for (const [lang, what] of [['ko', 'Korean'], ['zh', 'Chinese'], ['de', '24-hour "15 Uhr"'], ['ar', 'Arabic-Indic digits']]) {
    it(`finds the day grid with ${what} hour labels and scrolls to the current hour`, async () => {
      await open(new Date(2026, 10, 13, 15, 10), lang)
      await expect.poll(() => page.evaluate(dayGrid), { timeout: 5000 }).toBe('grid')
      expect(await labelTop(15)).toBeCloseTo(26, 0)
      expect(await rowTop(15)).toBeCloseTo(20, 0)
      await page.close()
    })
  }

  // Google draws the grid in the account's own time zone. The Mac in London at 15:10 with the
  // account kept on New York: the now line sits in the 10 AM row, and the card opens there, never on 3 PM.
  it("scrolls to the hour of Google's now line, in the account's own time zone", async () => {
    for (const [shift, lang] of [[-5, 'en'], [2, 'de']] as const) {
      await open(new Date(2026, 10, 13, 15, 10), lang, shift)
      await expect.poll(() => page.evaluate(dayGrid), { timeout: 5000 }).toBe('grid')
      const hour = 15 + shift
      expect(await rowTop(hour)).toBeCloseTo(20, 0)
      expect(await page.evaluate(() => document.getElementById('now')?.getBoundingClientRect().top)).toBeCloseTo(20 + (10 * 42) / 60, 0)
      if (shift === -5) await page.screenshot({ path: join(SHOTS, 'f-cal-card', 'companion-fixture-mac-1510-account-1010.png') })
      // Scrolled away, the next show finds the same hour.
      await page.evaluate(() => { document.getElementById('grid')?.scrollTo(0, 0) })
      expect(await page.evaluate(dayGrid)).toBe('grid')
      expect(await rowTop(hour)).toBeCloseTo(20, 0)
      await page.close()
    }
  })

  // The hours between the clocks give the zone only up to a day. The account's is the one in a zone
  // places use, so a Mac at UTC-1 with the account at UTC+11 is 12 hours behind it, never ahead, and a Mac in Hawaii
  // with the account in New Zealand (summer, UTC+13) 23 hours behind. The day the page drew is the account's.
  it("answers the account's zone from the zones places use, and the day it drew", async () => {
    const at = new Date(Date.UTC(2026, 10, 13, 20, 10))
    for (const [timezoneId, shift, day] of [
      ['Atlantic/Azores', 12, 14],
      ['Pacific/Honolulu', 23, 14],
      ['Europe/London', -5, 13],
      ['Pacific/Auckland', -23, 13],
      ['America/New_York', 0, 13]
    ] as const) {
      await open(at, 'en', shift, timezoneId)
      await expect.poll(() => page.evaluate(dayGrid), { timeout: 5000 }).toBe('grid')
      const read = await page.evaluate(() => {
        const w = window as unknown as { __cluZoneOffset?: number; __cluPageDay?: number }
        return { offset: w.__cluZoneOffset, day: new Date(w.__cluPageDay ?? Number.NaN).getDate() }
      })
      expect(read, timezoneId).toEqual({ offset: shift * 60, day })
      await page.close()
    }
  })

  it('tells the now line from hour lines drawn as thin elements, early and late in the hour', async () => {
    for (const [minute, shift] of [[2, 3], [58, -2]] as const) {
      await open(new Date(2026, 10, 13, 9, minute), 'en', shift)
      await expect.poll(() => page.evaluate(dayGrid), { timeout: 5000 }).toBe('grid')
      // Hour lines as their own 1 px elements across the grid (they repeat, so none is the now line), and an
      // unpainted thin box.
      await page.evaluate(() => {
        const day = document.getElementById('day')
        for (let h = 0; h < 24; h++) day?.insertAdjacentHTML('beforeend', `<div style="position:absolute;left:40px;right:0;top:${h * 42}px;height:1px;background:#ddd"></div>`)
        day?.insertAdjacentHTML('beforeend', '<div style="position:absolute;left:0;right:0;top:300px;height:2px"></div>')
        document.getElementById('grid')?.scrollTo(0, 0)
      })
      expect(await page.evaluate(dayGrid)).toBe('grid')
      expect(await rowTop(9 + shift)).toBeCloseTo(20, 0)
      await page.close()
    }
  })

  it('reads bare 24-hour labels at the hour lines, early and late in the day', async () => {
    for (const [hour, at] of [[15, 26], [0, 0], [23, 26]] as const) {
      await open(new Date(2026, 10, 13, hour, 10))
      await page.evaluate(() => {
        document.body.innerHTML = '<div id="grid" style="position:absolute;inset:0;overflow-y:auto"><div style="height:1008px;position:relative">' +
          Array.from({ length: 23 }, (_, i) => `<span style="position:absolute;top:${(i + 1) * 42}px">${String(i + 1).padStart(2, '0')}:00</span>`).join('') +
          '</div></div>'
      })
      expect(await page.evaluate(dayGrid)).toBe('grid')
      const scroll = await page.evaluate(() => document.getElementById('grid')?.scrollTop ?? -1)
      if (hour === 0) expect(scroll).toBe(0)
      else if (hour === 23) expect(scroll).toBe(1008 - 255)
      else expect(await page.evaluate((h) => [...document.querySelectorAll('span')].find((s) => s.textContent === `${h}:00`)?.getBoundingClientRect().top, hour)).toBeCloseTo(at, 0)
      await page.close()
    }
  })

  it('counts event times inside the grid as noise, never as the grid', async () => {
    await open(new Date(2026, 10, 13, 9, 0))
    await expect.poll(() => page.evaluate(dayGrid), { timeout: 5000 }).toBe('grid')
    // Short chip labels with digits at the half hours (Calendar's "9:30" chips) and a stray label: still the hour rows.
    await page.evaluate(() => {
      const day = document.getElementById('day')
      for (let h = 2; h < 23; h += 3) day?.insertAdjacentHTML('beforeend', `<b style="position:absolute;left:60px;top:${h * 42 + 21}px">${h}:30</b>`)
      day?.insertAdjacentHTML('beforeend', '<b style="position:absolute;left:60px;top:700px">Room 4</b>')
      document.getElementById('grid')?.scrollTo(0, 0)
    })
    expect(await page.evaluate(dayGrid)).toBe('grid')
    expect(await labelTop(9)).toBeCloseTo(26, 0)
    await page.close()
  })

  it('answers "page" for a drawn page without a day grid, and "" for an empty one', async () => {
    // Google's day view in a shape the script does not know (no hour labels): drawn, so the browser shows it after
    // its fallback, unscrolled.
    await open(new Date(2026, 10, 13, 11, 36), 'none')
    await expect.poll(() => page.evaluate(() => document.querySelectorAll('.hour').length), { timeout: 5000 }).toBe(24)
    expect(await page.evaluate(dayGrid)).toBe('page')
    expect(await page.evaluate(() => document.getElementById('grid')?.scrollTop)).toBe(0)
    // Dates, a mini month, junk: never the grid.
    await page.evaluate(() => {
      document.body.innerHTML = '<div style="height:2000px">' + Array.from({ length: 30 }, (_, i) => `<b>${i + 1}</b>`).join('') +
        '<i>13pm</i><i>99:00</i><i>' + 'x'.repeat(5000) + '</i></div>'
    })
    expect(await page.evaluate(dayGrid)).toBe('page')
    await page.evaluate(() => {
      document.body.innerHTML = '<div style="display:grid;grid-template-columns:repeat(7,30px);grid-auto-rows:30px">' +
        Array.from({ length: 35 }, (_, i) => `<b>${(i % 31) + 1}</b>`).join('') + '</div>'
    })
    expect(await page.evaluate(dayGrid)).toBe('page')
    await page.evaluate(() => { document.body.innerHTML = '' })
    expect(await page.evaluate(dayGrid)).toBe('')
    await page.close()
  })

  it('shows no second line late in the evening, with no meeting left today', async () => {
    await open(new Date(2026, 10, 13, 23, 20))
    await expect.poll(() => page.evaluate(dayGrid), { timeout: 5000 }).toBe('grid')
    expect(await page.evaluate(nextEvent)).toBe('')
    await page.close()
  })
})

// The card is never an empty box. With nothing left today the day view still shows its hour rows and the
// now line, with a short plain line over its top; anything left takes the line away.
describe("the Calendar card's nothing-left line", () => {
  const note = () => page.evaluate(() => {
    const el = document.querySelector('[data-clu-nothing-left]')
    if (!el) return null
    const r = el.getBoundingClientRect()
    return { text: el.textContent, top: r.top, bottom: r.bottom, width: r.width, color: getComputedStyle(el).color, bg: getComputedStyle(el).backgroundColor }
  })
  // What a person sees: hour labels and the now line inside the card, under the line.
  const visible = () => page.evaluate(() => {
    const inCard = (el: Element | null) => { const r = el?.getBoundingClientRect(); return !!r && r.height > 0 && r.bottom > 20 && r.top < 255 }
    return {
      labels: [...document.querySelectorAll('.hour span')].filter(inCard).length,
      now: inCard(document.getElementById('now'))
    }
  })

  it('says so at 11:28 PM on a day with nothing left, over the hour rows and the now line', async () => {
    await open(new Date(2026, 10, 15, 23, 28))
    await expect.poll(() => page.evaluate(dayGrid), { timeout: 5000 }).toBe('grid')
    expect(await page.evaluate(nextEvent)).toBe('')
    const line = await note()
    expect(line?.text).toBe('Nothing else today')
    expect(line?.top).toBe(0)
    expect(line?.bottom).toBe(20)
    expect(line?.width).toBe(238)
    // Google's own paper and ink, never a white box: the hour rows and the now line show under it.
    expect(line?.bg).toBe('rgb(248, 249, 250)')
    expect(line?.color).toBe('rgb(60, 64, 67)')
    const seen = await visible()
    expect(seen.labels).toBeGreaterThanOrEqual(4)
    expect(seen.now).toBe(true)
    const dir = join(SHOTS, 'f-cal-empty')
    mkdirSync(dir, { recursive: true })
    await page.screenshot({ path: join(dir, 'companion-fixture-2328-nothing-left.png') })
    // The next show runs it again: one line, never two.
    expect(await page.evaluate(dayGrid)).toBe('grid')
    expect(await page.evaluate(() => document.querySelectorAll('[data-clu-nothing-left]').length)).toBe(1)
    await page.close()
  })

  it('stays away while a meeting is later today or going on, and comes back when none is', async () => {
    await open(new Date(2026, 10, 13, 11, 36))
    await expect.poll(() => page.evaluate(dayGrid), { timeout: 5000 }).toBe('grid')
    expect(await note()).toBeNull()
    mkdirSync(join(SHOTS, 'f-cal-empty'), { recursive: true })
    await page.screenshot({ path: join(SHOTS, 'f-cal-empty', 'companion-fixture-1136-meetings.png') })
    // The 12 PM meetings gone: an empty rest of the day.
    await page.evaluate(() => { for (const chip of document.querySelectorAll('[data-eventchip]')) chip.remove() })
    expect(await page.evaluate(dayGrid)).toBe('grid')
    expect((await note())?.text).toBe('Nothing else today')
    // A meeting going on now (11 to 12) with no time Rio can read: still something left, in any language.
    await page.evaluate(() => document.getElementById('day')?.insertAdjacentHTML('beforeend',
      '<div data-eventid="c" style="position:absolute;left:49px;width:92px;top:463px;height:40px">Besprechung</div>'))
    expect(await page.evaluate(dayGrid)).toBe('grid')
    expect(await note()).toBeNull()
    // A meeting that ended this morning is not.
    await page.evaluate(() => { const c = document.querySelector('[data-eventid="c"]') as HTMLElement; c.style.top = '379px' })
    expect(await page.evaluate(dayGrid)).toBe('grid')
    expect((await note())?.text).toBe('Nothing else today')
    await page.close()
  })

  it("reads what is left against Google's now line, in the account's own time zone and any language", async () => {
    // The Mac at 23:10, the account 5 hours behind (18:10): the 19:00 meetings are still to come.
    await open(new Date(2026, 10, 13, 23, 10), 'de', -5)
    await expect.poll(() => page.evaluate(dayGrid), { timeout: 5000 }).toBe('grid')
    expect(await note()).toBeNull()
    await page.close()
    // German labels at 23:10 with nothing left.
    await open(new Date(2026, 10, 13, 23, 10), 'de')
    await expect.poll(() => page.evaluate(dayGrid), { timeout: 5000 }).toBe('grid')
    expect((await note())?.text).toBe('Nothing else today')
    await page.close()
  })

  it('takes the line away when the page is no longer the day grid', async () => {
    await open(new Date(2026, 10, 15, 23, 28))
    await expect.poll(() => page.evaluate(dayGrid), { timeout: 5000 }).toBe('grid')
    expect(await note()).not.toBeNull()
    await page.evaluate(() => { document.body.innerHTML = '<p>Something went wrong</p>' })
    expect(await page.evaluate(dayGrid)).toBe('page')
    expect(await note()).toBeNull()
    await page.close()
  })
})
