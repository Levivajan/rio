import { describe, expect, it } from 'vitest'
import { computeLayout, DEFAULT_CHROME, effectiveSidebarWidth, storedSidebarWidth, toolbarBand } from './layout'
import { LOOK } from '../look/tokens'

const size = { width: 1280, height: 800 }

describe('computeLayout', () => {
  it('puts the card right of a 260 px sidebar, inset 10 top, right and bottom', () => {
    const l = computeLayout(size, { ...DEFAULT_CHROME, sidebarWidth: 260 })
    expect(l.pageRect).toEqual({ x: 260, y: 10, width: 1010, height: 780 })
    expect(l.sidebarRect).toEqual({ x: 0, y: 0, width: 260, height: 800 })
    expect(l.hotZone).toBeNull()
    expect(l.radius).toBe(6.5)
    expect(l.trafficLights).toBe(true)
    expect(l.trafficSpacer).toBe(66)
  })

  it('widens the docked sidebar to the Library while it is open, keeping 360 px of page; hidden, the floating sidebar takes that width', () => {
    const chrome = { ...DEFAULT_CHROME, libraryOpen: true }
    expect(computeLayout({ width: 1280, height: 800 }, chrome)).toMatchObject({ effectiveWidth: 417, pageRect: { x: 417, y: 10, width: 853, height: 780 } })
    expect(computeLayout({ width: 700, height: 800 }, chrome).effectiveWidth).toBe(340)
    expect(computeLayout({ width: 1280, height: 800 }, { ...chrome, sidebarHidden: true })).toMatchObject({ sidebarRect: { width: 417 }, pageRect: { x: 10, width: 1260 } })
    expect(computeLayout({ width: 1280, height: 800 }, { ...chrome, sidebarWidth: 420 }).effectiveWidth).toBe(420)
    // Focus mode floats the sidebar too: the Library keeps its width there and the page keeps its gutter.
    expect(computeLayout({ width: 1280, height: 800 }, { ...chrome, focusMode: true })).toMatchObject({ sidebarRect: { width: 417 }, pageRect: { x: 4, y: 0, width: 1276, height: 800 } })
  })
  it('widens the Library to the width its Spaces view asks for, never under 417 nor past the page room', () => {
    const chrome = { ...DEFAULT_CHROME, libraryOpen: true }
    expect(computeLayout({ width: 1600, height: 800 }, { ...chrome, libraryWidth: 860 }).effectiveWidth).toBe(860)
    expect(computeLayout({ width: 1000, height: 800 }, { ...chrome, libraryWidth: 860 }).effectiveWidth).toBe(640)
    expect(computeLayout({ width: 1600, height: 800 }, { ...chrome, libraryWidth: 100 }).effectiveWidth).toBe(417)
    expect(computeLayout({ width: 1600, height: 800 }, { ...chrome, libraryWidth: Number.NaN }).effectiveWidth).toBe(417)
    expect(computeLayout({ width: 1600, height: 800 }, { ...DEFAULT_CHROME, libraryWidth: 860 }).effectiveWidth).toBe(214)
  })
  it('insets the card 10 px on all sides with a 10 px hot zone when the sidebar is hidden', () => {
    const l = computeLayout(size, { ...DEFAULT_CHROME, sidebarHidden: true })
    expect(l.pageRect).toEqual({ x: 10, y: 10, width: 1260, height: 780 })
    expect(l.hotZone).toEqual({ x: 0, y: 0, width: 6, height: 800 })
    expect(l.sidebarRect).toEqual({ x: 0, y: 0, width: 214, height: 800 })
    expect(l.radius).toBe(6.5)
    expect(l.trafficLights).toBe(false)
  })

  it('runs the card edge to edge with a 4 px gutter and no radius in focus mode', () => {
    const l = computeLayout(size, { ...DEFAULT_CHROME, focusMode: true })
    expect(l.pageRect).toEqual({ x: 4, y: 0, width: 1276, height: 800 })
    expect(l.radius).toBe(0)
    expect(l.hotZone).toEqual({ x: 0, y: 0, width: 4, height: 800 })
    expect(l.trafficLights).toBe(false)
    // Focus mode wins over a visible sidebar.
    expect(computeLayout(size, { ...DEFAULT_CHROME, focusMode: true, sidebarHidden: false }).pageRect.x).toBe(4)
  })

  // macOS's bar is a 24 pt menu bar (37 pt on a display with a camera housing) over the 47.5 pt titlebar Rio gives
  // it; the browser measures the row's move (titlebarReveal) and the bar's bottom edge (titlebarCover).
  const bar24 = { titlebarReveal: 24, titlebarCover: 72 }
  const bar37 = { titlebarReveal: 37, titlebarCover: 85 }

  it('Moves a hidden sidebar\'s card and focus mode\'s page down by exactly what the revealed bar covers', () => {
    for (const bar of [bar24, bar37]) {
      const fs = { ...DEFAULT_CHROME, fullscreen: true, ...bar }
      // Sidebar shown: its column moves down by the row's shift (titlebarReveal, the menu bar's height) and holds the
      // buttons; the card moves down by the same shift, so the menu bar covers none of it.
      expect(computeLayout(size, fs).pageRect).toEqual({ x: 214, y: 10 + bar.titlebarReveal, width: 1056, height: 780 - bar.titlebarReveal })
      // Sidebar hidden with the floating sidebar away: no sidebar holds the window buttons, so the card's top is the
      // bar's bottom edge, nothing added on top of it (the buttons' row).
      expect(computeLayout(size, { ...fs, sidebarHidden: true }).pageRect).toEqual({ x: 10, y: bar.titlebarCover, width: 1260, height: 790 - bar.titlebarCover })
      expect(computeLayout(size, { ...fs, focusMode: true }).pageRect).toEqual({ x: 4, y: bar.titlebarCover, width: 1276, height: 800 - bar.titlebarCover })
    }
    const fs = { ...DEFAULT_CHROME, fullscreen: true, ...bar24 }
    // The row's move alone never moves the card: only the bar's measured edge does.
    expect(computeLayout(size, { ...fs, sidebarHidden: true, titlebarCover: 0 }).pageRect).toEqual({ x: 10, y: 10, width: 1260, height: 780 })
    expect(computeLayout(size, { ...fs, focusMode: true, titlebarCover: 0 }).pageRect).toEqual({ x: 4, y: 0, width: 1276, height: 800 })
    expect(computeLayout(size, { ...fs, sidebarHidden: true, titlebarCover: Number.NaN }).pageRect.y).toBe(10)
    expect(computeLayout(size, { ...fs, sidebarHidden: true, titlebarCover: -40 }).pageRect.y).toBe(10)
    expect(computeLayout(size, { ...fs, sidebarHidden: true, titlebarCover: 5000 }).pageRect.y).toBe(200)
    expect(computeLayout({ width: 600, height: 100 }, { ...fs, sidebarHidden: true, titlebarCover: 200 }).pageRect.height).toBe(0)
  })

  it('Under the floating sidebar the card moves by the menu bar alone, for 24, 30, 37 and 38 pt bars', () => {
    for (const menuBar of [24, 30, 37, 38]) {
      const cover = menuBar + 48
      const fs = { ...DEFAULT_CHROME, fullscreen: true, sidebarHidden: true, sidebarPeeking: true, titlebarReveal: menuBar, titlebarCover: cover }
      // The floating sidebar's own row holds the window buttons: the card moves exactly the bar (30 for 30, never 67).
      expect(computeLayout(size, fs).pageRect).toEqual({ x: 10, y: 10 + menuBar, width: 1260, height: 780 - menuBar })
      expect(computeLayout(size, { ...fs, toolbar: true }).pageRect.y).toBe(48 + menuBar)
      expect(computeLayout(size, { ...fs, devStrip: true }).pageRect.y).toBe(48 + menuBar)
      // The floating sidebar going away brings the buttons' row back; focus mode always has it.
      expect(computeLayout(size, { ...fs, sidebarPeeking: false }).pageRect.y).toBe(cover)
      expect(computeLayout(size, { ...fs, focusMode: true }).pageRect.y).toBe(cover)
      // Docked, the flag changes nothing.
      expect(computeLayout(size, { ...fs, sidebarHidden: false }).pageRect).toEqual(computeLayout(size, { ...fs, sidebarHidden: false, sidebarPeeking: false }).pageRect)
    }
    // Bar away, under a notch (shift 0, buttons on the bar) and junk: the card keeps its inset.
    const peek = { ...DEFAULT_CHROME, fullscreen: true, sidebarHidden: true, sidebarPeeking: true }
    expect(computeLayout(size, { ...peek, titlebarReveal: 0, titlebarCover: 0 }).pageRect.y).toBe(10)
    expect(computeLayout(size, { ...peek, titlebarReveal: 0, titlebarCover: 48 }).pageRect.y).toBe(10)
    expect(computeLayout(size, { ...peek, titlebarReveal: Number.NaN, titlebarCover: 78 }).pageRect.y).toBe(10)
    expect(computeLayout(size, { ...peek, titlebarReveal: 5000, titlebarCover: 5000 }).pageRect.y).toBe(210)
    // Through AppKit's slide the card follows the row shift step for step.
    expect([0, 6, 15, 23, 30].map((r) => computeLayout(size, { ...peek, titlebarReveal: r, titlebarCover: r + 48 }).pageRect.y)).toEqual([10, 16, 25, 33, 40])
  })

  it('Moves the sidebar\'s column and the card by exactly the menu bar\'s height in every mode, for 24, 30, 37 and 38 pt bars', () => {
    // The browser reads the menu bar's edge live from the bar window's top (titlebarReveal). The window keeps Rio's
    // titlebar height on the bar, so the buttons center 23.75 pt below that edge, on the moved row's line, and a card
    // with no sidebar row to hold them clears Rio's 47.5 pt row (titlebarCover), never the 104 pt bar window.
    for (const menuBar of [24, 30, 37, 38]) {
      const buttonCenter = menuBar + LOOK.window.trafficLights.centerY
      const fs = { ...DEFAULT_CHROME, fullscreen: true, titlebarReveal: menuBar, titlebarCover: Math.round(2 * buttonCenter - menuBar) }
      // The buttons center on the moved row's controls (the sidebar toggle, back and forward).
      expect(Math.abs(buttonCenter - (menuBar + LOOK.sidebar.topRow.centerY))).toBeLessThanOrEqual(0.5)
      const away = { ...fs, titlebarReveal: 0, titlebarCover: 0 }
      const moved = (extra: Partial<typeof fs>) => computeLayout(size, { ...fs, ...extra }).pageRect.y - computeLayout(size, { ...away, ...extra }).pageRect.y
      // Docked, toolbar mode and the Developer Mode strip: the card moves with the column, by the bar exactly.
      expect(moved({})).toBe(menuBar)
      expect(moved({ toolbar: true })).toBe(menuBar)
      expect(moved({ devStrip: true })).toBe(menuBar)
      // Hidden, floating over it, and focus mode: the card clears the menu bar and the buttons' row, nothing more.
      expect(computeLayout(size, { ...fs, sidebarHidden: true }).pageRect.y).toBe(menuBar + 48)
      expect(computeLayout(size, { ...fs, focusMode: true }).pageRect.y).toBe(menuBar + 48)
      expect(computeLayout(size, { ...fs, sidebarHidden: true }).pageRect.y).toBeLessThan(menuBar + 104)
    }
  })

  it('Puts toolbar mode\'s band and the Developer Mode strip under the bar with a hidden sidebar, and down by the row\'s shift with it shown', () => {
    const fs = { ...DEFAULT_CHROME, fullscreen: true, sidebarHidden: true, ...bar24 }
    // 72 + 38: the buttons center at 24 + 23.5, above the band's top at 72 - 10.
    expect(computeLayout(size, { ...fs, toolbar: true }).pageRect).toEqual({ x: 10, y: 110, width: 1260, height: 680 })
    expect(computeLayout(size, { ...fs, devStrip: true }).pageRect).toEqual({ x: 10, y: 110, width: 1260, height: 680 })
    expect(toolbarBand({ y: 110 })).toEqual({ top: 62, height: 48 })
    // Sidebar shown: the band moves down by the row's 24 pt shift beside the row, the card under it.
    expect(computeLayout(size, { ...fs, toolbar: true, sidebarHidden: false }).pageRect).toEqual({ x: 214, y: 72, width: 1056, height: 718 })
    expect(computeLayout(size, { ...fs, devStrip: true, sidebarHidden: false }).pageRect.y).toBe(72)
    expect(toolbarBand({ y: 72 })).toEqual({ top: 24, height: 48 })
    expect(computeLayout(size, { ...fs, ...bar37, toolbar: true, sidebarHidden: false }).pageRect.y).toBe(85)
    expect(computeLayout(size, { ...fs, sidebarHidden: false }).pageRect.y).toBe(34)
    expect(computeLayout(size, { ...fs, sidebarHidden: false, titlebarReveal: 0 }).pageRect.y).toBe(10)
    expect(computeLayout(size, { ...fs, sidebarHidden: false, titlebarReveal: Number.NaN }).pageRect.y).toBe(10)
    expect(computeLayout(size, { ...fs, sidebarHidden: false, titlebarReveal: 5000 }).pageRect.y).toBe(210)
    expect(computeLayout(size, { ...fs, toolbar: true, sidebarHidden: false, titlebarReveal: 0 }).pageRect.y).toBe(48)
    expect(computeLayout(size, { ...fs, toolbar: true, sidebarHidden: false, titlebarReveal: Number.NaN }).pageRect.y).toBe(48)
    expect(computeLayout(size, { ...fs, toolbar: true, sidebarHidden: false, titlebarReveal: 5000 }).pageRect.y).toBe(248)
    expect(computeLayout(size, { ...fs, toolbar: true, titlebarCover: 0 }).pageRect.y).toBe(48)
    expect(toolbarBand({ y: 48 })).toEqual({ top: 0, height: 48 })
    // Junk and a band taller than the card's top never go above the window.
    expect(toolbarBand({ y: 20 })).toEqual({ top: 0, height: 20 })
    expect(toolbarBand({ y: Number.NaN })).toEqual({ top: 0, height: 0 })
  })

  it('Follows the bar\'s edge point for point through its slide, down and back up', () => {
    const top = (titlebarCover: number, extra = {}) => computeLayout(size, { ...DEFAULT_CHROME, fullscreen: true, sidebarHidden: true, titlebarCover, ...extra }).pageRect.y
    const slide = [0, 4, 10, 30, 60, 72, 85]
    expect(slide.map((c) => top(c))).toEqual([10, 10, 10, 30, 60, 72, 85])
    expect([...slide].reverse().map((c) => top(c))).toEqual([85, 72, 60, 30, 10, 10, 10])
    expect(slide.map((c) => top(c, { sidebarHidden: false, focusMode: true }))).toEqual(slide)
    expect([4, 30, 72].map((c) => top(c, { toolbar: true }))).toEqual([48, 68, 110])
  })

  it('moves the card under the 38 px toolbar band in toolbar mode, sidebar shown or hidden; focus mode drops it', () => {
    const toolbar = { ...DEFAULT_CHROME, toolbar: true }
    expect(computeLayout(size, toolbar).pageRect).toEqual({ x: 214, y: 48, width: 1056, height: 742 })
    expect(computeLayout(size, { ...toolbar, sidebarHidden: true }).pageRect).toEqual({ x: 10, y: 48, width: 1260, height: 742 })
    expect(computeLayout(size, { ...toolbar, focusMode: true }).pageRect).toEqual({ x: 4, y: 0, width: 1276, height: 800 })
    expect(computeLayout({ width: 400, height: 30 }, toolbar).pageRect.height).toBe(0)
  })

  it('gives a page in Developer Mode the same band, and focus mode drops it', () => {
    const dev = { ...DEFAULT_CHROME, devStrip: true }
    expect(computeLayout(size, dev).pageRect).toEqual({ x: 214, y: 48, width: 1056, height: 742 })
    expect(computeLayout(size, { ...dev, toolbar: true }).pageRect.y).toBe(48)
    expect(computeLayout(size, { ...dev, focusMode: true }).pageRect.y).toBe(0)
  })

  it('clamps the effective width on a narrow window and leaves the stored width alone', () => {
    const chrome = { ...DEFAULT_CHROME, sidebarWidth: 400 }
    const narrow = computeLayout({ width: 700, height: 600 }, chrome)
    expect(narrow.effectiveWidth).toBe(315)
    expect(narrow.sidebarRect.width).toBe(315)
    expect(narrow.pageRect).toEqual({ x: 315, y: 10, width: 375, height: 580 })
    expect(chrome.sidebarWidth).toBe(400)
    // The same stored width comes back in full once the window is wide again.
    expect(computeLayout(size, chrome).effectiveWidth).toBe(400)
    // The minimum window (560) still leaves the sidebar 200 px beside 360 px of page.
    expect(computeLayout({ width: 560, height: 400 }, chrome).effectiveWidth).toBe(200)
  })

  it('falls back to 214 for a junk stored width and clamps to 164..500', () => {
    expect(computeLayout(size, { ...DEFAULT_CHROME, sidebarWidth: Number.NaN }).pageRect.x).toBe(214)
    expect(storedSidebarWidth(Number.POSITIVE_INFINITY)).toBe(214)
    expect(storedSidebarWidth(50)).toBe(164)
    expect(storedSidebarWidth(9000)).toBe(500)
    expect(storedSidebarWidth(321.6)).toBe(322)
    expect(effectiveSidebarWidth(260, Number.NaN)).toBe(164)
  })

  it('keeps the 66 px traffic-light spacer in full screen, where macOS reveals the lights at the top', () => {
    expect(computeLayout(size, DEFAULT_CHROME).trafficSpacer).toBe(66)
    const full = computeLayout(size, { ...DEFAULT_CHROME, fullscreen: true })
    expect(full.trafficSpacer).toBe(66)
    // The sidebar's 8 px inset, the spacer and the toggle's 3 px nudge start the toggle at 77, after the zoom light's
    // right edge at 19.75 + 2 * 23 + 6 = 71.75.
    const { firstCenterX, pitch, diameter } = LOOK.window.trafficLights
    expect(8 + full.trafficSpacer + 3).toBeGreaterThan(firstCenterX + 2 * pitch + diameter / 2)
    for (const chrome of [{ ...DEFAULT_CHROME, fullscreen: true, sidebarHidden: true }, { ...DEFAULT_CHROME, fullscreen: true, focusMode: true }]) {
      expect(computeLayout(size, chrome).trafficSpacer).toBe(66)
    }
    expect(full.pageRect).toEqual({ x: 214, y: 10, width: 1056, height: 780 })
  })

  it('never returns negative or fractional rects for junk sizes', () => {
    for (const s of [{ width: Number.NaN, height: -5 }, { width: 3, height: 3 }, { width: 100.7, height: Number.POSITIVE_INFINITY }]) {
      for (const chrome of [DEFAULT_CHROME, { ...DEFAULT_CHROME, sidebarHidden: true }, { ...DEFAULT_CHROME, focusMode: true }]) {
        const l = computeLayout(s, chrome)
        for (const r of [l.pageRect, l.sidebarRect, l.hotZone].filter((x) => x !== null)) {
          for (const v of Object.values(r)) {
            expect(Number.isInteger(v)).toBe(true)
            expect(v).toBeGreaterThanOrEqual(0)
          }
        }
      }
    }
  })
})
