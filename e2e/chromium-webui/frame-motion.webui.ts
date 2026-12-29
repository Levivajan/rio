// Frame and motion checks in the frame and overlay WebUIs. Shots go to $CLU_SHOTS_DIR/frame-motion.
import { expect, harnessTest, state, WINDOW, type Harness } from './fixture'

const test = harnessTest('frame-motion')

test('the grabber above the card shows only while the pointer is in the top margin', async ({ ui }) => {
  const zone = ui.frame.locator('[data-shell="card-grabber-zone"]')
  const grabber = zone.locator('[data-shell="card-grabber"]')
  const opacity = () => grabber.evaluate((el) => getComputedStyle(el).opacity)
  const box = await zone.boundingBox()
  if (!box) throw new Error('no grabber zone')
  expect(box.height).toBe(10)
  await ui.page.mouse.move(box.x + box.width / 2, 300)
  await expect.poll(opacity).toBe('0')
  await ui.shot('grabber-rest')
  await ui.page.mouse.move(box.x + box.width / 2, box.y + 5)
  await expect.poll(opacity).toBe('1')
  await ui.shot('grabber-hover')
  await ui.page.mouse.move(box.x + box.width / 2, 300)
  await expect.poll(opacity).toBe('0')
})

const host = (ui: Harness, path: string[], value: unknown) =>
  ui.page.evaluate(([p, v]) => (window as unknown as { cluFakeHost: { edit(path: string[], value: unknown): void } }).cluFakeHost.edit(p as string[], v), [path, value] as const)
const hostCalls = (ui: Harness, name: string) =>
  ui.page.evaluate((n) => (window as unknown as { cluFakeHost: { calls: { name: string; payload: unknown }[] } }).cluFakeHost.calls.filter((c) => c.name === n).map((c) => c.payload), name)

const PEEK_ID = '88888888-8888-4888-8888-888888888888'

/** Hides the sidebar and opens the floating one as the browser publishes it. */
async function float(ui: Harness, props: Record<string, unknown>) {
  await ui.frameDoc().evaluate(() => window.clu.shell.toggleSidebar({}))
  await expect.poll(async () => (await state(ui)).windows[WINDOW]?.shell.sidebar.hidden).toBe(true)
  const s = await state(ui)
  const w = s.windows[WINDOW]
  const width = (w?.shell.sidebar.width ?? 214) + 16
  const surfaces = w?.overlay.surfaces ?? []
  await host(ui, ['windows', WINDOW, 'overlay', 'surfaces'], [
    ...surfaces,
    { instanceId: PEEK_ID, surface: 'sidebar-peek', layer: 'passive', modality: 'passive', slot: 3, focus: false, openedFrom: null, rect: { x: 0, y: 0, width, height: w?.shell.layout.sidebarRect.height ?? 800 }, props }
  ])
  const doc = ui.page.frameLocator('iframe.passive[data-slot="3"]')
  await expect(doc.locator('[data-shell="sidebar-peek"]')).toBeVisible()
  return doc
}

test('the floating sidebar carries the window buttons at their docked place; they run the window commands', async ({ ui }) => {
  await host(ui, ['windows', WINDOW, 'focused'], true)
  const doc = await float(ui, {})
  const lights = doc.locator('[data-shell="peek-lights"]')
  await expect(lights).toHaveAttribute('data-focused', 'true')
  await expect(doc.locator('[data-shell="sidebar-peek"]')).toHaveAttribute('data-motion', 'shown')
  await expect.poll(() => doc.locator('[data-shell="sidebar-peek"]').evaluate((el) => el.getAnimations().filter((a) => a.playState === 'running').length)).toBe(0)
  const close = await lights.locator('[data-light="close"]').boundingBox()
  const full = await lights.locator('[data-light="fullscreen"]').boundingBox()
  if (!close || !full) throw new Error('no lights')
  // The panel floats 5 in, the lights sit on its top row at the docked lights' place: centers 19.75 + 5, 23.75 + 5.
  expect(close.x + close.width / 2).toBeCloseTo(24.75, 1)
  expect(close.y + close.height / 2).toBeCloseTo(28.75, 1)
  expect(close.width).toBe(12)
  expect(full.x - close.x).toBe(46)
  await ui.shot('peek-lights-rest')
  const glyph = lights.locator('[data-light="minimize"] svg')
  await expect(glyph).toBeHidden()
  await lights.locator('[data-light="minimize"]').hover()
  await expect(glyph).toBeVisible()
  await ui.shot('peek-lights-hover')
  await lights.locator('[data-light="minimize"]').click()
  await lights.locator('[data-light="fullscreen"]').click()
  await expect.poll(() => hostCalls(ui, 'window.minimize')).toHaveLength(1)
  await expect.poll(() => hostCalls(ui, 'window.toggleFullscreen')).toHaveLength(1)
  await host(ui, ['windows', WINDOW, 'focused'], false)
  await expect(lights).toHaveAttribute('data-focused', 'false')
})

test('In full screen the floating sidebar draws no window buttons', async ({ ui }) => {
  await host(ui, ['windows', WINDOW, 'fullscreen'], true)
  const doc = await float(ui, {})
  await expect(doc.locator('[data-shell="sidebar-peek"]')).toHaveAttribute('data-motion', 'shown')
  await expect(doc.locator('[data-shell="peek-lights"]')).toHaveCount(0)
  await ui.shot('peek-fullscreen-no-lights')
})

// The timing (no slide out, no close request after the grace) is SidebarPeek.test.tsx's, on fake timers.
test('pinned (no page open), the floating sidebar shows at once, with no slide', async ({ ui }) => {
  const doc = await float(ui, { pinned: true })
  const peek = doc.locator('[data-shell="sidebar-peek"]')
  await expect(peek).toHaveAttribute('data-pinned', 'true')
  expect(await peek.evaluate((el) => el.getAnimations().filter((a) => a.playState === 'running').length)).toBe(0)
  await ui.shot('peek-pinned')
})

test('in full screen the top row keeps its room for the window buttons, so the toggle sits after them', async ({ ui }) => {
  const toggle = ui.frame.locator('[data-shell="sidebar-toggle"]')
  const left = async () => (await toggle.boundingBox())?.x
  const windowed = await left()
  // The zoom button's right edge: 19.75 + 2 * 23 + 6.
  expect(windowed).toBeGreaterThanOrEqual(71.75)
  await host(ui, ['windows', WINDOW, 'fullscreen'], true)
  // Hiding and showing the sidebar makes the fake browser lay the window out again, now in full screen.
  for (let i = 0; i < 2; i++) await ui.frameDoc().evaluate(() => window.clu.shell.toggleSidebar({}))
  await expect.poll(async () => (await state(ui)).windows[WINDOW]?.shell.sidebar.hidden).toBe(false)
  await expect.poll(async () => (await state(ui)).windows[WINDOW]?.shell.layout.trafficSpacer).toBe(66)
  await expect.poll(left).toBe(windowed)
  await ui.shot('fullscreen-top-row')
})

test('the revealed full-screen bar moves the whole sidebar column down, nothing over the pill or the tiles', async ({ ui }) => {
  const box = async (sel: string) => {
    const b = await ui.frame.locator(sel).first().boundingBox()
    if (!b) throw new Error(`no ${sel}`)
    return b
  }
  const parts = ['[data-surface="top-row"]', '[data-shell="url-pill"]', '.clu-favorites']
  const rest = await Promise.all(parts.map(box))
  await host(ui, ['windows', WINDOW, 'fullscreen'], true)
  await host(ui, ['windows', WINDOW, 'shell', 'titlebarReveal'], 52)
  await expect.poll(async () => (await box(parts[0] as string)).y).toBeCloseTo((rest[0]?.y ?? 0) + 52, 0)
  const shown = await Promise.all(parts.map(box))
  for (const [i, b] of shown.entries()) expect(b.y).toBeCloseTo((rest[i]?.y ?? 0) + 52, 0)
  // Top row, pill and tiles keep their order with no overlap, and the pill is drawn where it is.
  const [row, pill, tiles] = shown
  if (!row || !pill || !tiles) throw new Error('missing part')
  expect(row.y + row.height).toBeLessThanOrEqual(pill.y + 0.5)
  expect(pill.y + pill.height).toBeLessThanOrEqual(tiles.y + 0.5)
  await expect(ui.frame.locator('[data-shell="url-pill"]')).toBeVisible()
  const onTop = await ui.frame.locator('[data-shell="url-pill"]').evaluate((el) => {
    const r = el.getBoundingClientRect()
    const at = document.elementFromPoint(r.left + r.width / 2, r.top + r.height / 2)
    return !!at && el.contains(at)
  })
  expect(onTop).toBe(true)
  // The footer stays in the window.
  const footer = await box('.clu-footer')
  expect(footer.y + footer.height).toBeLessThanOrEqual(ui.page.viewportSize()?.height ?? 800)
  await ui.shot('fullscreen-bar-shown')
  await host(ui, ['windows', WINDOW, 'shell', 'titlebarReveal'], 0)
  await expect.poll(async () => (await box(parts[1] as string)).y).toBeCloseTo(rest[1]?.y ?? 0, 0)
})

test('With the sidebar hidden in full screen, the card moves down by exactly what the revealed bar covers', async ({ ui }) => {
  const card = ui.frame.locator('[data-surface="page-card"]').first()
  const cardTop = async () => (await card.boundingBox())?.y ?? -1
  await host(ui, ['windows', WINDOW, 'fullscreen'], true)
  // A 37 pt menu bar over the 47.5 pt titlebar: the row moves 37, the bar's edge is 85 below the top.
  await host(ui, ['windows', WINDOW, 'shell', 'titlebarReveal'], 37)
  await host(ui, ['windows', WINDOW, 'shell', 'titlebarCover'], 85)
  // The docked sidebar's row holds the buttons: its card moves down by the row's 37 pt shift, below the menu bar (the
  // fake browser lays the window out again on a sidebar toggle).
  for (let i = 0; i < 2; i++) await ui.frameDoc().evaluate(() => window.clu.shell.toggleSidebar({}))
  await expect.poll(async () => (await state(ui)).windows[WINDOW]?.shell.sidebar.hidden).toBe(false)
  await expect.poll(cardTop).toBe(47)
  // The window buttons on the bar center 23.75 below the menu bar (Rio's titlebar height kept there): the row's
  // sidebar toggle, back and forward center on that line, 37 + 23.5.
  const row = ui.frame.locator('[data-surface="top-row"]')
  for (const control of [row.locator('[data-shell="sidebar-toggle"]'), row.getByRole('button', { name: 'Go back' }), row.getByRole('button', { name: 'Go forward' })]) {
    const b = await control.first().boundingBox()
    if (!b) throw new Error('top row control missing')
    expect(Math.abs(b.y + b.height / 2 - (37 + 23.75))).toBeLessThanOrEqual(0.5)
  }
  await ui.shot('fullscreen-docked-bar-shown')
  // Hiding the sidebar makes the fake browser lay the window out with the bar: the card's top is its edge, no row added.
  await ui.frameDoc().evaluate(() => window.clu.shell.toggleSidebar({}))
  await expect.poll(async () => (await state(ui)).windows[WINDOW]?.shell.sidebar.hidden).toBe(true)
  await expect.poll(cardTop).toBe(85)
  // Nothing of Rio's draws above the card but the window's background, where the buttons sit (x 0 to 66, center y 60.5).
  const inRow = await ui.frameDoc().evaluate(() => {
    const at = document.elementFromPoint(40, 60.5)
    return at ? at.closest('[data-surface="page-card"], [data-surface="top-row"], button') === null : false
  })
  expect(inRow).toBe(true)
  await ui.shot('fullscreen-hidden-bar-shown')
  // The bar gone: the card goes back up to the inset.
  await host(ui, ['windows', WINDOW, 'shell', 'titlebarReveal'], 0)
  await host(ui, ['windows', WINDOW, 'shell', 'titlebarCover'], 0)
  for (let i = 0; i < 2; i++) await ui.frameDoc().evaluate(() => window.clu.shell.toggleSidebar({}))
  await expect.poll(async () => (await state(ui)).windows[WINDOW]?.shell.sidebar.hidden).toBe(true)
  await expect.poll(cardTop).toBe(10)
  await ui.shot('fullscreen-hidden-bar-gone')
})

test('In full screen the floating sidebar\'s row moves by the menu bar, its controls on the window buttons\' line', async ({ ui }) => {
  await host(ui, ['windows', WINDOW, 'fullscreen'], true)
  // A 30 pt menu bar: the window buttons on the bar center 30 + 23.75 below the window's top.
  await host(ui, ['windows', WINDOW, 'shell', 'titlebarReveal'], 30)
  await host(ui, ['windows', WINDOW, 'shell', 'titlebarCover'], 78)
  const doc = await float(ui, {})
  const row = doc.locator('[data-surface="top-row"]')
  await expect(row).toHaveAttribute('data-titlebar-reveal', '30')
  await expect.poll(() => doc.locator('[data-shell="sidebar-peek"]').evaluate((el) => el.getAnimations().filter((a) => a.playState === 'running').length)).toBe(0)
  for (const control of [row.locator('[data-shell="sidebar-toggle"]'), row.getByRole('button', { name: 'Go back' }), row.getByRole('button', { name: 'Go forward' })]) {
    const b = await control.first().boundingBox()
    if (!b) throw new Error('floating row control missing')
    expect(Math.abs(b.y + b.height / 2 - (30 + 23.75))).toBeLessThanOrEqual(0.5)
  }
  await ui.shot('fullscreen-floating-bar-shown')
})

test('Under the floating sidebar the card moves by the 30 pt bar alone, never a 67 pt drop', async ({ ui }) => {
  await host(ui, ['windows', WINDOW, 'fullscreen'], true)
  await host(ui, ['windows', WINDOW, 'shell', 'titlebarReveal'], 30)
  await host(ui, ['windows', WINDOW, 'shell', 'titlebarCover'], 78)
  await ui.frameDoc().evaluate(() => window.clu.shell.toggleSidebar({}))
  await expect.poll(async () => (await state(ui)).windows[WINDOW]?.shell.sidebar.hidden).toBe(true)
  const card = ui.frame.locator('[data-surface="page-card"]').first()
  const cardTop = async () => (await card.boundingBox())?.y ?? -1
  // The floating sidebar away: the buttons' row above the card.
  await expect.poll(async () => (await state(ui)).windows[WINDOW]?.shell.layout.pageRect.y).toBe(78)
  await expect.poll(cardTop).toBe(78)
  // The floating sidebar out: its own row holds the window buttons, so the card sits 10 + 30 down, no band.
  await ui.frameDoc().evaluate(() => window.clu.shell.setSidebarPeek({ open: true }))
  await expect.poll(async () => (await state(ui)).windows[WINDOW]?.shell.layout.pageRect.y).toBe(40)
  await expect.poll(cardTop).toBe(40)
  await ui.shot('fullscreen-floating-card-by-the-bar')
  // It goes with the bar still out: the buttons' row comes back.
  await ui.frameDoc().evaluate(() => window.clu.shell.setSidebarPeek({ open: false }))
  await expect.poll(async () => (await state(ui)).windows[WINDOW]?.shell.layout.pageRect.y).toBe(78)
})

test('The floating sidebar\'s row sits on the window buttons\' line while the bar shows with no row shift, and through the slide', async ({ ui }) => {
  await host(ui, ['windows', WINDOW, 'fullscreen'], true)
  // A notched MacBook: full screen places the window under the menu bar, so the row moves 0 and the bar reaches 48
  // below the window's top; the buttons center 23.75 below it.
  await host(ui, ['windows', WINDOW, 'shell', 'titlebarReveal'], 0)
  await host(ui, ['windows', WINDOW, 'shell', 'titlebarCover'], 48)
  const doc = await float(ui, {})
  const row = doc.locator('[data-surface="top-row"]')
  await expect.poll(() => doc.locator('[data-shell="sidebar-peek"]').evaluate((el) => el.getAnimations().filter((a) => a.playState === 'running').length)).toBe(0)
  const controls = [row.locator('[data-shell="sidebar-toggle"]'), row.getByRole('button', { name: 'Go back' }), row.getByRole('button', { name: 'Go forward' })]
  const onLine = async (line: number) => {
    for (const control of controls) {
      await expect.poll(async () => {
        const b = await control.first().boundingBox()
        return b ? Math.abs(b.y + b.height / 2 - line) : 99
      }).toBeLessThanOrEqual(0.5)
    }
  }
  await onLine(23.75)
  await ui.shot('fullscreen-floating-notch-bar-shown')
  // AppKit's slide on any display: the bar window's top still above the window (shift 0, cover 28), then the menu bar
  // coming in step by step, and back out: the row follows the buttons at every step.
  for (const [shift, cover] of [[0, 28], [1, 49], [12, 60], [24, 72], [12, 60], [1, 49], [0, 28]] as const) {
    await host(ui, ['windows', WINDOW, 'shell', 'titlebarReveal'], shift)
    await host(ui, ['windows', WINDOW, 'shell', 'titlebarCover'], cover)
    await expect(row).toHaveAttribute('data-titlebar-reveal', String(shift))
    await onLine(shift + 23.75)
  }
  // The bar gone: the row goes back to its resting place under the panel's inset.
  await host(ui, ['windows', WINDOW, 'shell', 'titlebarCover'], 0)
  await onLine(5 + 7.5 + 16)
})

test('In toolbar mode the band moves down under the revealed bar, beside the shown sidebar\'s row too', async ({ ui }) => {
  const card = ui.frame.locator('[data-surface="page-card"]').first()
  const band = ui.frame.locator('[data-shell="toolbar"]')
  const pill = band.locator('[data-shell="url-pill"]')
  const top = async (l: typeof card) => (await l.boundingBox())?.y ?? -1
  await host(ui, ['windows', WINDOW, 'fullscreen'], true)
  // A 24 pt menu bar: the row moves 24, the bar's edge is 72 below the top.
  await host(ui, ['windows', WINDOW, 'shell', 'titlebarReveal'], 24)
  await host(ui, ['windows', WINDOW, 'shell', 'titlebarCover'], 72)
  await ui.frameDoc().evaluate(() => window.clu.commands.run({ id: 'shell.toolbar' }))
  // Sidebar shown: the band moves down by the row's 24 pt shift, so the menu bar never covers the field; the card
  // stays under the band.
  await expect.poll(() => top(card)).toBe(72)
  await expect.poll(() => top(band)).toBe(24)
  await expect.poll(() => top(pill)).toBe(24 + 23.5 - 15)
  await ui.shot('fullscreen-docked-toolbar-bar-shown')
  await ui.frameDoc().evaluate(() => window.clu.shell.toggleSidebar({}))
  await expect.poll(async () => (await state(ui)).windows[WINDOW]?.shell.sidebar.hidden).toBe(true)
  // The bar's 72 pt edge + the 38 pt band; the band starts at the edge less the card inset, its field centered 23.5
  // below that, and the buttons (center y 47.5) stay above it.
  await expect.poll(() => top(card)).toBe(110)
  await expect.poll(() => top(band)).toBe(62)
  await expect.poll(() => top(pill)).toBe(62 + 23.5 - 15)
  const inRow = await ui.frameDoc().evaluate(() => {
    const at = document.elementFromPoint(40, 47.5)
    return at ? at.closest('[data-surface="page-card"], [data-shell="toolbar"], button') === null : false
  })
  expect(inRow).toBe(true)
  await ui.shot('fullscreen-hidden-toolbar-bar-shown')
  // The bar gone: band and card go back to the top.
  await host(ui, ['windows', WINDOW, 'shell', 'titlebarReveal'], 0)
  await host(ui, ['windows', WINDOW, 'shell', 'titlebarCover'], 0)
  for (let i = 0; i < 2; i++) await ui.frameDoc().evaluate(() => window.clu.shell.toggleSidebar({}))
  await expect.poll(async () => (await state(ui)).windows[WINDOW]?.shell.sidebar.hidden).toBe(true)
  await expect.poll(() => top(card)).toBe(48)
  await expect.poll(() => top(band)).toBe(0)
})

// The floating sidebar slides in on the spring and out on the ease-in, both transitions on transform, watched
// through the DevTools Animation domain and the panel's right edge on every frame the overlay draws.
test('the floating sidebar slides in with the overshoot and out after the grace', async ({ ui }) => {
  const cdp = await ui.page.context().newCDPSession(ui.page)
  const started: { type: string; name: string; duration: number; easing: string }[] = []
  cdp.on('Animation.animationStarted', ({ animation }) => {
    started.push({ type: animation.type, name: animation.name, duration: animation.source?.duration ?? 0, easing: animation.source?.easing ?? '' })
  })
  await cdp.send('Animation.enable')
  // The panel's right edge on every frame, from the overlay document's start, before the peek mounts.
  const attached = ui.page.waitForEvent('frameattached')
  const doc = float(ui, {})
  const frame = await attached
  await frame.waitForLoadState('domcontentloaded')
  await frame.evaluate(() => {
    const w = window as unknown as { cluB64: [number, number, string][] }
    w.cluB64 = []
    const tick = (t: number) => {
      const el = document.querySelector<HTMLElement>('[data-shell="sidebar-peek"]')
      if (el) w.cluB64.push([t, el.getBoundingClientRect().right, el.dataset.motion ?? ''])
      requestAnimationFrame(tick)
    }
    requestAnimationFrame(tick)
  })
  const peek = (await doc).locator('[data-shell="sidebar-peek"]')
  await expect(peek).toHaveAttribute('data-motion', 'shown')
  await expect.poll(() => peek.evaluate((el) => el.getAnimations().filter((a) => a.playState === 'running').length)).toBe(0)
  const rest = await peek.evaluate((el) => (el as HTMLElement).offsetLeft + (el as HTMLElement).offsetWidth)
  const samples = await frame.evaluate(() => (window as unknown as { cluB64: [number, number, string][] }).cluB64)
  const first = samples[0]
  if (!first) throw new Error('no frames')
  expect(first[1]).toBeLessThan(0)
  expect(first[2]).toBe('enter')
  const moving = samples.filter(([, right]) => right > 0 && right < rest - 1)
  expect(moving.length).toBeGreaterThanOrEqual(3)
  const peak = Math.max(...samples.map(([, right]) => right))
  expect(peak).toBeGreaterThan(rest + 1)
  expect(peak).toBeLessThan(rest + 4)
  const settled = samples.find(([, right], i) => i > 0 && Math.abs(right - rest) < 0.5 && samples.slice(i).every(([, r]) => Math.abs(r - rest) < 0.5))
  if (!settled) throw new Error('never settled')
  // About 250 ms from the first frame to rest (the frame clock's resolution aside).
  expect(settled[0] - first[0]).toBeGreaterThan(150)
  expect(settled[0] - first[0]).toBeLessThan(330)
  expect(started).toContainEqual(expect.objectContaining({ type: 'CSSTransition', name: 'transform', duration: 250 }))
  await ui.shot('peek-slid-in')

  // Out: the pointer leaves (a synthetic pointerout, no real input), the grace, then the 90 ms ease-in and the close.
  await frame.evaluate(() => {
    const w = window as unknown as { cluB64: [number, number, string][] }
    w.cluB64 = []
  })
  await peek.dispatchEvent('pointerover', { pointerId: 1, bubbles: true })
  await peek.dispatchEvent('pointerout', { pointerId: 1, bubbles: true, relatedTarget: null })
  await expect(peek).toHaveAttribute('data-motion', 'leaving')
  await expect.poll(() => hostCalls(ui, 'shell.setSidebarPeek')).toContainEqual({ open: false, instanceId: PEEK_ID, escape: false })
  const out = await frame.evaluate(() => (window as unknown as { cluB64: [number, number, string][] }).cluB64)
  const leaving = out.filter(([, , motion]) => motion === 'leaving')
  expect(leaving.filter(([, right]) => right > 0 && right < rest - 1).length).toBeGreaterThanOrEqual(2)
  expect(started).toContainEqual(expect.objectContaining({ type: 'CSSTransition', name: 'transform', duration: 90 }))
  await cdp.detach()
})
