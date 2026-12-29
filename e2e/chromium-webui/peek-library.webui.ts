// the ui:fake harness: with the sidebar hidden, the floating sidebar shows the bottom-left pop-up of new
// files on hover and opens the Library from its Library button, as the docked one does, and holds itself open while the
// Library or a pop-up row's Rename is open. The retract timing is SidebarPeek.test.tsx's, on fake timers; the browser's
// half (the widget widening in place, the hold and the keyboard) is CluSidebarPeekOpensTheLibraryAndStaysHeld.
import { expect, harnessTest, state, WINDOW, type Harness } from './fixture'

const test = harnessTest('chromium-f-peek-library')

type Host = { cluFakeHost: { edit(path: string[], value: unknown): void; calls: { name: string; payload: unknown }[] } }
const host = (ui: Harness, path: string[], value: unknown) =>
  ui.page.evaluate(([p, v]) => (window as unknown as Host).cluFakeHost.edit(p as string[], v), [path, value] as const)
const hostCalls = (ui: Harness, name: string) =>
  ui.page.evaluate((n) => (window as unknown as Host).cluFakeHost.calls.filter((c) => c.name === n).map((c) => c.payload), name)

/** Hides the sidebar and opens the floating one as the browser publishes it, at the layout's sidebar width. */
async function float(ui: Harness, id = 'peek-b70') {
  await ui.frameDoc().evaluate(() => window.clu.shell.toggleSidebar({}))
  await expect.poll(async () => (await state(ui)).windows[WINDOW]?.shell.sidebar.hidden).toBe(true)
  await placePeek(ui, id)
  const doc = ui.page.frameLocator('iframe.passive[data-slot="3"]')
  await expect(doc.locator('[data-shell="sidebar-peek"]')).toBeVisible()
  return doc
}

/** The browser sizes the peek's widget to the sidebar rect plus the bleed, and resizes it in place when that changes. */
async function placePeek(ui: Harness, id = 'peek-b70') {
  const w = (await state(ui)).windows[WINDOW]
  const rect = w?.shell.layout.sidebarRect ?? { width: 214, height: 800 }
  const others = (w?.overlay.surfaces ?? []).filter((s) => s.instanceId !== id)
  await host(ui, ['windows', WINDOW, 'overlay', 'surfaces'], [
    ...others,
    { instanceId: id, surface: 'sidebar-peek', layer: 'passive', modality: 'passive', slot: 3, focus: false, openedFrom: null, rect: { x: 0, y: 0, width: rect.width + 16, height: rect.height }, props: {} }
  ])
}

test('the floating sidebar shows the pop-up of recent files on hover and opens the Library, held open while it is', async ({ ui }) => {
  await ui.page.goto('/?downloads=1')
  await expect(ui.frame.locator('nav.clu-sidebar')).toBeVisible()
  const doc = await float(ui)
  const peek = doc.locator('[data-shell="sidebar-peek"]')
  const button = peek.getByRole('button', { name: 'View Library' })

  // Resting on the Library button lists the newest files right on the floating sidebar.
  await button.hover()
  const recent = peek.getByRole('list', { name: 'Recent files' })
  await expect(recent).toBeVisible()
  await expect(recent.locator('.clu-library-peek-title')).toHaveCount(4)
  await ui.shot('peek-recent-files')

  // A new screenshot rises at the bottom left of the floating sidebar too (the pointer stays on it, off the button).
  await peek.locator('nav.clu-sidebar').hover({ position: { x: 100, y: 140 } })
  await expect(recent).toHaveCount(0)
  await host(ui, ['screenshotArrivals'], [{ name: 'Screenshot 2026-11-09 at 18.58.12.png', kind: 'image', at: Date.now() }])
  await expect(peek.getByRole('list', { name: 'Just added' }).getByRole('button', { name: /^Screenshot 2026-11-09 at 18\.58\.12\.png/ })).toBeVisible()
  await ui.shot('peek-just-added')

  // The Library button opens the Library in the floating sidebar, which holds itself open while it shows.
  await button.click()
  await expect.poll(() => hostCalls(ui, 'archive.open')).toHaveLength(1)
  await expect.poll(async () => (await state(ui)).windows[WINDOW]?.shell.layout.sidebarRect.width).toBeGreaterThanOrEqual(417)
  await placePeek(ui)
  await expect(peek.locator('.clu-sidebar-library')).toBeVisible()
  await expect(peek).toHaveAttribute('data-held', 'true')
  await expect.poll(() => hostCalls(ui, 'shell.holdSidebarPeek')).toEqual([{ held: true }])
  await ui.shot('peek-library')

  // Closed from its back arrow, the Library releases the hold.
  await peek.getByRole('button', { name: 'Back to tabs' }).click()
  await expect(peek).toHaveAttribute('data-held', 'false')
  await expect.poll(() => hostCalls(ui, 'shell.holdSidebarPeek')).toEqual([{ held: true }, { held: false }])
  // The panel narrowing from the Library's width and handing the keyboard back sends a leave with the pointer
  // still on it. The floating sidebar keeps its tabs in place past the grace and the slide; main retracts it once the
  // pointer is really off.
  await peek.evaluate((el) => el.dispatchEvent(new PointerEvent('pointerout', { bubbles: true, relatedTarget: null })))
  await peek.evaluate(() => new Promise((resolve) => setTimeout(resolve, 165 + 150 + 300)))
  await expect(peek).toHaveAttribute('data-leaving', 'false')
  await expect(peek.locator('.clu-sidebar-library')).toHaveCount(0)
  await expect(peek.locator('nav.clu-sidebar')).toBeVisible()
  expect(await hostCalls(ui, 'shell.setSidebarPeek')).toEqual([])
  await ui.shot('peek-back-pointer-stays')

  // Escape closes the Library that holds it, so a held peek always has a way out. The pointer is
  // still on it, so the floating sidebar stays.
  await button.click()
  await placePeek(ui)
  await expect(peek).toHaveAttribute('data-held', 'true')
  await ui.page.keyboard.press('Escape')
  await expect.poll(() => hostCalls(ui, 'archive.close')).toHaveLength(2)
  await expect(peek).toHaveAttribute('data-held', 'false')
  expect(await hostCalls(ui, 'shell.setSidebarPeek')).toEqual([])
})

// A space card's name in the floating sidebar's Library closes the Library before it switches, so the browser sees the
// floating sidebar showing the new space and shows no space toast over the page (CluSidebarPeekSpaceSwitchInFocusModeKeepsIt).
test('the Library in the floating sidebar closes before a space card switches spaces', async ({ ui }) => {
  await ui.page.goto('/')
  await expect(ui.frame.locator('nav.clu-sidebar')).toBeVisible()
  const doc = await float(ui)
  const peek = doc.locator('[data-shell="sidebar-peek"]')
  await peek.getByRole('button', { name: 'View Library' }).click()
  await expect.poll(() => hostCalls(ui, 'archive.open')).toHaveLength(1)
  await placePeek(ui)
  await peek.getByRole('tab', { name: 'Spaces' }).click()
  await placePeek(ui)
  const other = peek.locator('.clu-library-spaces .clu-space-card').nth(1)
  await other.locator('.clu-space-card-name button').click()
  const order = () => ui.page.evaluate(() => (window as unknown as Host).cluFakeHost.calls
    .map((c) => c.name).filter((n) => n === 'archive.close' || n === 'spaces.switch'))
  await expect.poll(order).toEqual(['archive.close', 'spaces.switch'])
  await expect(peek.locator('.clu-sidebar-library')).toHaveCount(0)
  await expect(peek.locator('nav.clu-sidebar')).toBeVisible()
})

// A row's native menu in the floating sidebar (Reveal Tab): the menu's closing sends a leave with the pointer still on
// the panel. The floating sidebar stays past the grace and the slide; main decides once its hold ends. The pointer's
// next enter brings back the overlay's own grace.
test("a row menu's leave keeps the floating sidebar until main decides", async ({ ui }) => {
  await ui.page.goto('/')
  await expect(ui.frame.locator('nav.clu-sidebar')).toBeVisible()
  // A row menu carries the peek's instance as openedFrom, which the guard takes only as a UUID.
  const id = '99999999-9999-4999-8999-999999999999'
  const doc = await float(ui, id)
  const peek = doc.locator('[data-shell="sidebar-peek"]')
  const row = peek.locator('[data-tab-id]').first()
  await row.click({ button: 'right' })
  await expect.poll(() => hostCalls(ui, 'tabs.openMenu')).toHaveLength(1)
  expect(((await hostCalls(ui, 'tabs.openMenu'))[0] as { openedFrom?: string }).openedFrom).toBe(id)
  // The menu goes as the native one does once Reveal Tab runs, and its leave comes.
  const w = (await state(ui)).windows[WINDOW]
  await host(ui, ['windows', WINDOW, 'overlay', 'surfaces'], (w?.overlay.surfaces ?? []).filter((s) => s.surface !== 'menu'))
  await peek.evaluate((el) => el.dispatchEvent(new PointerEvent('pointerout', { bubbles: true, relatedTarget: null })))
  await peek.evaluate(() => new Promise((resolve) => setTimeout(resolve, 165 + 150 + 300)))
  await expect(peek).toHaveAttribute('data-leaving', 'false')
  await expect(peek.locator('nav.clu-sidebar')).toBeVisible()
  expect(await hostCalls(ui, 'shell.setSidebarPeek')).toEqual([])
  await ui.shot('peek-row-menu-leave-stays')

  // The pointer moves on the panel, then really leaves: the usual grace slides it out and asks to close.
  await peek.locator('nav.clu-sidebar').hover({ position: { x: 100, y: 140 } })
  await peek.evaluate((el) => el.dispatchEvent(new PointerEvent('pointerout', { bubbles: true, relatedTarget: null })))
  await expect.poll(() => hostCalls(ui, 'shell.setSidebarPeek')).toEqual([{ open: false, instanceId: id, escape: false }])
})

test('The rail foot shows Share Rio after the back arrow, and shares from its rect', async ({ ui }) => {
  await ui.frame.locator('nav.clu-sidebar').getByRole('button', { name: 'View Library' }).click()
  const foot = ui.frame.locator('.clu-library-rail-foot')
  await expect(foot.getByRole('button')).toHaveCount(2)
  const share = foot.getByRole('button', { name: 'Share Rio' })
  const m = await share.evaluate((el) => {
    const rail = (el.closest('.clu-library-rail') as Element).getBoundingClientRect()
    const r = el.getBoundingClientRect()
    const g = (el.querySelector('svg') as Element).getBoundingClientRect()
    const back = (el.closest('.clu-library-rail-foot')?.querySelector('button') as Element).getBoundingClientRect()
    return { cx: r.left + r.width / 2 - rail.left, cy: r.top + r.height / 2, backCy: back.top + back.height / 2, w: g.width, h: g.height }
  })
  // The share glyph is centered at x 89.25 and drawn 15.5 x 16.5; Share Rio sits on the back arrow's row.
  expect(Math.abs(m.cx - 89.25)).toBeLessThanOrEqual(0.5)
  expect(m.cy).toBe(m.backCy)
  expect({ w: m.w, h: m.h }).toEqual({ w: 16, h: 17 })
  await ui.shot('library-share-rio')
  await share.click()
  await expect.poll(() => hostCalls(ui, 'archive.shareRio')).toHaveLength(1)
  const [sent] = (await hostCalls(ui, 'archive.shareRio')) as { anchor: { x: number; width: number } }[]
  expect(Math.abs((sent?.anchor.x ?? 0) + (sent?.anchor.width ?? 0) / 2 - 89.25)).toBeLessThanOrEqual(0.5)
  await expect(ui.frame.locator('.clu-library')).toBeVisible()
})
