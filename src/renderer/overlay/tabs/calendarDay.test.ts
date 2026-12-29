import { describe, expect, it } from 'vitest'
import { cleanDayEvents, cleanNowOffset, DAY_CARD, dayRange, dayView, hourLabel, oneLineChip, type DayEvent } from './calendarDay'

const at = (h: number, m = 0) => new Date(2026, 10, 19, h, m)
const ev = (start: number, end: number, title: string, allDay = false): DayEvent => ({ start, end, title, allDay })

// The Calendar card's own day view.
describe('the Calendar day card model', () => {
  it("puts the current hour's line 20.5 pt down, six rows 42 pt apart, and the now line in its row", () => {
    const view = dayView([], at(11, 36))
    expect(view.hours.map((h) => h.label)).toEqual(['11 AM', '12 PM', '1 PM', '2 PM', '3 PM', '4 PM'])
    expect(view.hours.map((h) => h.top)).toEqual([20.5, 62.5, 104.5, 146.5, 188.5, 230.5])
    expect(view.now).toBeCloseTo(20.5 + (36 * 42) / 60)
    // Late in the evening the rows stop at 11 PM, with the now line in its row inside the card.
    const late = dayView([], at(23, 28))
    expect(late.hours[0]?.label).toBe('6 PM')
    expect(late.hours.at(-1)?.label).toBe('11 PM')
    expect(late.now).toBeGreaterThan(230.5)
    expect(late.now).toBeLessThan(DAY_CARD.height)
    expect(dayView([], at(0, 5)).hours[0]?.label).toBe('12 AM')
  })

  // The events are the account's, so the rows, the now line and what is left follow its clock.
  it("follows the account's zone the browser sends, not the Mac's clock", () => {
    // The Mac at 11:36, the account three hours behind: 8:36 there.
    const west = dayView([ev(600, 660, 'Ten o\'clock')], at(11, 36), -180)
    expect(west.hours[0]?.label).toBe('8 AM')
    expect(west.now).toBeCloseTo(20.5 + (36 * 42) / 60)
    expect(west.chips.map((c) => c.top)).toEqual([20.5 + 2 * 42])
    expect(west.nothingLeft).toBe(false)
    // Five hours ahead past midnight: 4:36 the next morning there, so the 10 o'clock meeting is still to come.
    const east = dayView([ev(600, 660, 'Ten')], at(23, 36), 300)
    expect(east.hours[0]?.label).toBe('4 AM')
    expect(east.nothingLeft).toBe(false)
    // The Mac's own clock for none, and the same for junk.
    expect(dayView([], at(11, 36), cleanNowOffset(undefined)).hours[0]?.label).toBe('11 AM')
    for (const junk of [null, '60', 1441, -1441, 30.5]) expect(cleanNowOffset(junk)).toBe(0)
    expect(cleanNowOffset(-180)).toBe(-180)
  })

  it('lays the meetings out as chips under their hours, side by side where they overlap', () => {
    const view = dayView([ev(720, 780, 'Executive sync'), ev(720, 750, 'Review'), ev(870, 885, 'Standup'), ev(540, 600, 'Breakfast')], at(11, 36))
    // Breakfast ended before the first row: above the card's top, so it is not drawn.
    expect(view.chips.map((c) => c.title)).toEqual(['Executive sync', 'Review', 'Standup'])
    const [sync, review, standup] = view.chips
    const span = DAY_CARD.width - DAY_CARD.chipLeft - DAY_CARD.chipRight
    expect(sync).toMatchObject({ top: 62.5, height: 41, left: 49, width: span / 2 - 2, time: '12 \u2013 1pm', oneLine: false })
    expect(review).toMatchObject({ top: 62.5, height: 20, left: 49 + span / 2, width: span / 2 - 2, oneLine: true })
    expect(standup).toMatchObject({ top: 20.5 + 3.5 * 42, height: DAY_CARD.minChip, left: 49, width: span - 2, oneLine: true })
    expect(standup && oneLineChip(standup)).toBe('Standup, 2:30pm')
    expect(review && oneLineChip({ ...review, title: '' })).toBe('(No title), 12pm')
    // Three that overlap through one another share three columns; the third takes the first column free at its start.
    const chain = dayView([ev(720, 840, 'A'), ev(750, 780, 'B'), ev(780, 810, 'C'), ev(800, 830, 'D')], at(11))
    expect(chain.chips.map((c) => [c.title, Math.round(c.left)])).toEqual([['A', 49], ['B', 111], ['C', 111], ['D', 173]])
    // A meeting going on since before the first row still shows its part in the card.
    expect(dayView([ev(600, 720, 'Long')], at(11, 30)).chips[0]?.top).toBeLessThan(20.5)
  })

  it('says nothing is left only when no meeting is later or going on, whatever the all-day events', () => {
    expect(dayView([], at(23, 28)).nothingLeft).toBe(true)
    expect(dayView([ev(0, 1440, 'Offsite', true)], at(9)).nothingLeft).toBe(true)
    expect(dayView([ev(480, 540, 'Done')], at(9)).nothingLeft).toBe(true)
    expect(dayView([ev(480, 600, 'Going on')], at(9)).nothingLeft).toBe(false)
    expect(dayView([ev(1380, 1440, 'Later')], at(9)).nothingLeft).toBe(false)
    const view = dayView([ev(0, 1440, 'Offsite', true), ev(720, 780, 'Sync')], at(9))
    expect(view.allDay).toEqual(['Offsite'])
    expect(view.chips.map((c) => c.title)).toEqual(['Sync'])
  })

  it('writes times as Google does and hours as the design card does', () => {
    expect(dayRange(720, 780)).toBe('12 \u2013 1pm')
    expect(dayRange(660, 750)).toBe('11am \u2013 12:30pm')
    expect(dayRange(1380, 1440)).toBe('11pm \u2013 12am')
    expect(dayRange(0, 30)).toBe('12 \u2013 12:30am')
    expect([0, 11, 12, 13, 23].map(hourLabel)).toEqual(['12 AM', '11 AM', '12 PM', '1 PM', '11 PM'])
  })

  it('keeps only real events from the props', () => {
    const raw = [
      { start: 720, end: 780, title: 'Sync', allDay: false },
      { start: 600, end: 660, title: 'x'.repeat(500) },
      { start: 30, end: 90, title: 7, allDay: 'yes' },
      { start: 500, end: 900, title: 'Offsite', allDay: true },
      { start: 780, end: 780, title: 'Empty' },
      { start: 1440, end: 1440, title: 'Midnight' },
      { start: 60.5, end: 90, title: 'Half' },
      { start: '60', end: 90, title: 'String' },
      null, 'junk', 3, []
    ]
    expect(cleanDayEvents(raw)).toEqual([
      ev(720, 780, 'Sync'),
      ev(600, 660, 'x'.repeat(120)),
      ev(30, 90, ''),
      ev(0, 1440, 'Offsite', true)
    ])
    for (const junk of [undefined, null, 'events', { start: 1 }]) expect(cleanDayEvents(junk)).toEqual([])
    expect(cleanDayEvents(Array.from({ length: 60 }, (_, i) => ev(i, i + 1, `${i}`)))).toHaveLength(DAY_CARD.maxEvents)
  })
})
