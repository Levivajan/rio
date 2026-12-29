// Split, media and Peek flows in the frame and overlay WebUIs over the FakeBridge: a split row in the sidebar over
// Chromium's own pane chrome, the drop preview while a sidebar tab is dragged over the page, Separate from the key
// table, and the media card's pause, play and jump. The browser side of the same flows is clu_browsertests
// CluSplit*, CluMedia*, CluPeek* and CluMini*. Screenshots go to $CLU_SHOTS_DIR/chromium-m6-ui.
import { expect, harnessTest, state, tab, WINDOW, type Harness } from './fixture'

const test = harnessTest('chromium-m6-ui')

type FakeHost = { cluFakeHost: { edit(path: string[], value: unknown): void; calls: { name: string; payload: unknown }[] } }

test('a split is one sidebar row over Chromium pane chrome; Separate ends it', async ({ ui }) => {
  const nav = ui.frame.locator('nav.clu-sidebar')
  const made = await ui.frameDoc().evaluate(([a, b]) => window.clu.split.create({ tabIds: [a, b], dir: 'row' }), [tab(20), tab(21)] as const)
  expect(made.ok).toBe(true)
  const splitId = made.ok ? made.value.splitId : ''
  const row = nav.locator(`[data-split-id="${splitId}"]`)
  await expect(row).toBeVisible()
  await expect(row.locator('[data-split-member]')).toHaveCount(2)
  await expect(row).toHaveAttribute('data-active', 'true')
  // Chromium draws the panes' bars, divider and outline: the frame draws none.
  await expect(ui.frame.locator(`[data-split-view="${splitId}"][data-native="true"]`)).toHaveCount(1)
  await expect(ui.frame.locator('[data-split-pane-bar]')).toHaveCount(0)
  await ui.shot('split-row')

  await ui.frameDoc().evaluate(() => window.clu.commands.run({ id: 'split.separate' }))
  await expect(row).toHaveCount(0)
  await expect(nav.locator(`[data-tab-id="${tab(20)}"]`)).toBeVisible()
  await expect(nav.locator(`[data-tab-id="${tab(21)}"]`)).toBeVisible()
})

// A split holds up to 4 panes. A third tab dropped on a pane edge joins the split; the frame draws each
// hosted pane's bar, and the bar's close button closes that pane while the others stay a split.
test('a third pane joins the split with its own bar, and closing it keeps two panes', async ({ ui }) => {
  const nav = ui.frame.locator('nav.clu-sidebar')
  const made = await ui.frameDoc().evaluate(([a, b]) => window.clu.split.create({ tabIds: [a, b], dir: 'row' }), [tab(20), tab(21)] as const)
  expect(made.ok).toBe(true)
  const splitId = made.ok ? made.value.splitId : ''
  const joined = await ui.frameDoc().evaluate(([c, b]) => window.clu.split.dropTab({ tabId: c, targetTabId: b, edge: 'right' }), [tab(23), tab(21)] as const)
  expect(joined.ok).toBe(true)
  const third = joined.ok ? joined.value.splitId : ''
  const row = nav.locator(`[data-split-id="${third}"]`)
  await expect(row.locator('[data-split-member]')).toHaveCount(3)
  await expect(nav.locator(`[data-split-id="${splitId}"]`)).toHaveCount(0)
  const bars = ui.frame.locator('[data-split-pane-bar]')
  await expect(bars).toHaveCount(3)
  const boxes = await Promise.all([0, 1, 2].map((i) => bars.nth(i).boundingBox()))
  // Side by side at even shares.
  expect(Math.abs((boxes[0]?.width ?? 0) - (boxes[2]?.width ?? 0))).toBeLessThanOrEqual(1)
  expect(boxes[1]?.x ?? 0).toBeGreaterThan((boxes[0]?.x ?? 0) + (boxes[0]?.width ?? 0))
  // Each bar is a 32 pt pane toolbar, back, forward and the URL on every pane; the focused pane
  // adds reload, site controls and split.
  expect(boxes[0]?.height).toBe(32)
  for (const id of [tab(20), tab(21), tab(23)]) {
    const bar = ui.frame.locator(`[data-split-pane-bar="${id}"]`)
    await expect(bar.getByRole('button', { name: 'Back' })).toBeVisible()
    await expect(bar.getByRole('button', { name: 'Forward' })).toBeVisible()
    await expect(bar.locator('[data-split-pane-url]')).not.toBeEmpty()
  }
  const focused = ui.frame.locator('[data-split-pane][data-focused="true"] [data-split-pane-bar]')
  await expect(focused).toHaveCount(1)
  await expect(focused.getByRole('button', { name: 'Reload' })).toBeVisible()
  await expect(focused.getByRole('button', { name: 'Separate pane' })).toBeVisible()
  await expect(ui.frame.locator('[data-split-pane][data-focused="false"] [aria-label="Reload"]')).toHaveCount(0)
  // The pane glyphs on a 16 pt box (reload, split and close were 14 and 12), and the host darker than its path.
  for (const name of ['Reload', 'Separate pane', 'Close pane']) {
    const box = await focused.getByRole('button', { name }).locator('svg').boundingBox()
    expect(box?.width, name).toBe(16)
  }
  await expect(ui.frame.locator('[data-split-pane-url] .clu-split-bar-url-rest').first()).toHaveCSS('color', 'rgb(127, 127, 127)')
  await ui.shot('split-three-panes')

  await ui.frame.locator(`[data-split-pane-bar="${tab(23)}"] [aria-label="Close pane"]`).click()
  await expect(bars).toHaveCount(0)
  await expect(nav.locator('[data-split-member]')).toHaveCount(2)
  await expect(ui.frame.locator('[data-split-view][data-native="true"]')).toHaveCount(1)
})

test('dragging a tab over the page previews half of the pane toward the edge', async ({ ui }) => {
  await ui.frameDoc().evaluate((id) => window.clu.tabs.activate({ tabId: id }), tab(20))
  await ui.frameDoc().evaluate((id) => window.clu.split.dragState({ phase: 'start', tabId: id }), tab(21))
  await ui.frameDoc().evaluate(([dragged, target]) => window.clu.split.dragState({ phase: 'hover', tabId: dragged, targetTabId: target, edge: 'right' }), [tab(21), tab(20)] as const)
  const zone = ui.overlay.locator(`[data-split-drop-zone="${tab(20)}"][data-edge="right"]`)
  await expect(zone).toBeVisible()
  const s = await state(ui)
  const page = s.windows[WINDOW]?.shell.layout.pageRect
  const box = await zone.boundingBox()
  expect(Math.round(box?.width ?? 0)).toBe(Math.floor((page?.width ?? 0) / 2))
  await ui.shot('split-drop-preview')

  await ui.frameDoc().evaluate((id) => window.clu.split.dragState({ phase: 'cancel', tabId: id }), tab(21))
  await expect(zone).toHaveCount(0)
  expect((await state(ui)).windows[WINDOW]?.splitDrop).toBeNull()
})

// The real gesture: press the row, move, let go. The press switches to the dragged tab first, so the page must come back
// to the tab from before it; the calls above never took that path.
async function dragRow(ui: Harness, n: number, toX: number, toY: number, whileHeld: () => Promise<void>): Promise<void> {
  const at = ui.frame.locator(`nav.clu-sidebar [data-tab-id="${tab(n)}"]`)
  // hover() waits until the row rests: a split just made slides the rows under it.
  await at.hover({ position: { x: 60, y: 16 } })
  const row = await at.boundingBox()
  if (!row) throw new Error('no row')
  const { mouse } = ui.page
  await mouse.down()
  await mouse.move(row.x + 70, row.y + row.height / 2 + 8, { steps: 3 })
  await mouse.move(toX, toY, { steps: 8 })
  await whileHeld()
  await mouse.up()
}

test('a sidebar row dragged onto the page edge makes a split, and a second one joins it', async ({ ui }) => {
  const nav = ui.frame.locator('nav.clu-sidebar')
  await nav.locator(`[data-tab-id="${tab(20)}"]`).click()
  await expect.poll(async () => (await state(ui)).windows[WINDOW]?.activeTabId).toBe(tab(20))
  const page = (await state(ui)).windows[WINDOW]?.shell.layout.pageRect
  if (!page) throw new Error('no page')
  const x = page.x + page.width - 20
  const y = page.y + page.height / 2
  await dragRow(ui, 21, x, y, async () => {
    await expect(ui.overlay.locator(`[data-split-drop-zone="${tab(20)}"][data-edge="right"]`)).toBeVisible()
    await ui.shot('split-real-drag')
  })
  await expect(nav.locator('[data-split-member]')).toHaveCount(2)
  expect((await state(ui)).windows[WINDOW]?.splitView?.panes.map((p) => p.tabId)).toEqual([tab(20), tab(21)])
  // With the split on screen the press waits, so its panes stay to aim at.
  await dragRow(ui, 23, x, y, async () => {
    await expect(ui.overlay.locator(`[data-split-drop-zone="${tab(21)}"][data-edge="right"]`)).toBeVisible()
  })
  await expect.poll(async () => (await state(ui)).windows[WINDOW]?.splitView?.panes.map((p) => p.tabId)).toEqual([tab(20), tab(21), tab(23)])
})

test('a row dragged over the page and let go in its middle leaves the pressed tab on screen', async ({ ui }) => {
  await ui.frame.locator(`nav.clu-sidebar [data-tab-id="${tab(20)}"]`).click()
  const page = (await state(ui)).windows[WINDOW]?.shell.layout.pageRect
  if (!page) throw new Error('no page')
  await dragRow(ui, 21, page.x + page.width / 2, page.y + page.height / 2, async () => {
    await expect.poll(async () => (await state(ui)).windows[WINDOW]?.activeTabId).toBe(tab(20))
  })
  await expect.poll(async () => (await state(ui)).windows[WINDOW]?.activeTabId).toBe(tab(21))
  expect((await state(ui)).windows[WINDOW]?.splitView).toBeNull()
})

test('a second tab that plays waits behind the media card and opens on a hover', async ({ ui }) => {
  const second = ui.frame.getByRole('region', { name: 'Also playing' })
  await expect(second).toBeHidden()
  await ui.shot('media-stack-closed')
  await ui.frame.getByRole('region', { name: 'Now playing' }).hover()
  await expect(second).toBeVisible()
  await expect.poll(async () => (await second.boundingBox())?.height).toBe(33)
  await ui.shot('media-stack-open')
  await second.getByRole('button', { name: /^(Play|Pause)$/ }).hover()
  await expect(second).toBeVisible()
})

test('the media card pauses and plays a background tab and jumps to it', async ({ ui }) => {
  const card = ui.frame.locator('.clu-media-card[aria-label="Now playing"]')
  await expect(card).toBeVisible()
  const tabId = (await card.getAttribute('data-media-tab-id')) ?? ''
  await expect(card).toHaveAttribute('data-state', 'playing')
  await card.getByRole('button', { name: 'Pause', exact: true }).click()
  await expect(card).toHaveAttribute('data-state', 'paused')
  await ui.shot('media-card-paused')
  await card.getByRole('button', { name: 'Play', exact: true }).click()
  await expect(card).toHaveAttribute('data-state', 'playing')
  await card.locator('.clu-media-title').click()
  await expect.poll(async () => (await state(ui)).windows[WINDOW]?.activeTabId).toBe(tabId)
})

// The Peek names its site and has Back, Forward, Reload and Copy link in a bar over the page.
test('the Peek bar names the site and drives the Peek page', async ({ ui }) => {
  const set = (path: string[], value: unknown) =>
    ui.page.evaluate(([p, v]) => (window as unknown as FakeHost).cluFakeHost.edit(p as string[], v), [path, value] as const)
  const page = (await state(ui)).windows[WINDOW]?.shell.layout.pageRect ?? { x: 270, y: 10, width: 1000, height: 780 }
  const width = Math.round(page.width * 0.81)
  const cardRect = { x: Math.round(page.x + (page.width - width) / 2), y: 12, width, height: 776 }
  const peek = { seq: 1, url: 'https://example.org/essays/slow-software?ref=home', host: 'example.org', title: 'Slow software', favicon: null, canGoBack: true, canGoForward: false, loading: false, originRect: { x: 400, y: 120, width: 120, height: 20 }, cardRect, summary: 'An essay on software that takes its time. It compares three editors.' }
  await set(['windows', WINDOW, 'peek'], peek)
  const list = (await state(ui)).windows[WINDOW]?.overlay.surfaces ?? []
  await set(['windows', WINDOW, 'overlay', 'surfaces'], [...list, { instanceId: 'peek-1', surface: 'peek', layer: 'under-peek', modality: 'passive', props: {}, openedFrom: null, focus: false, rect: null, slot: null }])
  const doc = ui.page.frameLocator('#under-peek')
  const bar = doc.locator('[data-peek-bar]')
  await expect(bar.locator('[data-peek-site]')).toHaveText('example.org/essays/slow-software?ref=home')
  await expect(bar.getByRole('button', { name: 'Forward' })).toBeDisabled()
  await expect.poll(() => ui.page.frame({ url: /layer=under-peek/ })?.evaluate(() => document.getAnimations().filter((a) => a.playState === 'running').length)).toBe(0)
  const [cardBox, barBox, summaryBox] = await Promise.all([doc.locator('[data-peek-card]'), bar, doc.locator('[data-peek-summary]')].map((l) => l.boundingBox()))
  // The browser puts the page 32 px down (CluPeek::kBarHeight), the summary strip between.
  expect(barBox?.y).toBe(cardBox?.y)
  expect(barBox?.height).toBe(32)
  expect(summaryBox?.y).toBe((cardBox?.y ?? 0) + 32)
  await bar.getByRole('button', { name: 'Back' }).click()
  await bar.getByRole('button', { name: 'Copy link' }).click()
  const calls = await ui.page.evaluate(() => (window as unknown as FakeHost).cluFakeHost.calls.filter((c) => c.name === 'peek.nav' || c.name === 'peek.copyUrl'))
  expect(calls.map((c) => c.name)).toEqual(['peek.nav', 'peek.copyUrl'])
  await ui.shot('peek-bar')
  await set(['windows', WINDOW, 'peek'], { ...peek, loading: true, canGoForward: true })
  await expect(bar.getByRole('button', { name: 'Stop' })).toBeVisible()
  await expect(bar.getByRole('button', { name: 'Forward' })).toBeEnabled()
})
