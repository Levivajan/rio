// Beta features in the ui:fake harness: Library search in the command bar, Reader in Peek and Privacy per space, each
// behind its switch (off by default). The switches are set straight in the fake's state, as the settings tab would.
import { expect, harnessTest, state, WINDOW, type Harness } from './fixture'

const test = harnessTest('chromium-beta-reader')

type Host = { cluFakeHost: { edit(path: string[], value: unknown): void; calls: { name: string; payload: unknown }[] } }
const host = (ui: Harness, path: string[], value: unknown) =>
  ui.page.evaluate(([p, v]) => (window as unknown as Host).cluFakeHost.edit(p as string[], v), [path, value] as const)
const hostCalls = (ui: Harness, name: string) =>
  ui.page.evaluate((n) => (window as unknown as Host).cluFakeHost.calls.filter((c) => c.name === n).map((c) => c.payload), name)

async function openBar(ui: Harness, text: string): Promise<void> {
  await ui.page.locator('#frame').focus()
  await ui.page.keyboard.press('Meta+t')
  const input = ui.overlay.getByRole('combobox', { name: 'Search or enter URL' })
  await expect(input).toBeFocused()
  await input.pressSequentially(text)
}

test('Library search lists matching files and archived tabs under their headers, and only with its switch on', async ({ ui }) => {
  await ui.page.goto('/?downloads=1')
  await expect(ui.frame.locator('nav.clu-sidebar')).toBeVisible()
  await openBar(ui, 'invoice')
  await expect(ui.overlay.locator('.clu-cmd-row').nth(0)).toBeVisible()
  await expect(ui.overlay.locator('.clu-cmd-row[data-group="library"]')).toHaveCount(0)
  await ui.page.keyboard.press('Escape')
  await expect(ui.overlay.getByRole('combobox', { name: 'Search or enter URL' })).toHaveCount(0)

  await host(ui, ['settings', 'global', 'beta.librarySearch'], true)
  await openBar(ui, 'invoice')
  const lib = ui.overlay.locator('.clu-cmd-row[data-group="library"]')
  await expect(lib).toHaveCount(1)
  await expect(lib.first()).toContainText('invoice-2026-11.pdf')
  await expect(ui.overlay.locator('.clu-cmd-group-label', { hasText: 'Downloads' })).toBeVisible()
  await ui.shot('library-search')
  await ui.overlay.getByRole('combobox', { name: 'Search or enter URL' }).fill('older essay')
  await expect(ui.overlay.locator('.clu-cmd-group-label', { hasText: 'Archived tabs' })).toBeVisible()
  await ui.overlay.locator('.clu-cmd-row[data-group="library"]').first().click()
  expect((await hostCalls(ui, 'archive.restore')).length).toBe(1)
})

test('Reader in Peek turns the card into an article column with a text size control', async ({ ui }) => {
  const s = await state(ui)
  const page = s.windows[WINDOW]?.shell.layout.pageRect ?? { x: 270, y: 10, width: 1000, height: 780 }
  const width = Math.round(page.width * 0.81)
  const cardRect = { x: Math.round(page.x + (page.width - width) / 2), y: 12, width, height: 776 }
  await host(ui, ['windows', WINDOW, 'peek'], { seq: 1, url: 'https://example.org/essays/slow-software', host: 'example.org', title: 'Slow software', favicon: null, canGoBack: false, canGoForward: false, loading: false, originRect: { x: 400, y: 120, width: 120, height: 20 }, cardRect, summary: null })
  const list = (await state(ui)).windows[WINDOW]?.overlay.surfaces ?? []
  await host(ui, ['windows', WINDOW, 'overlay', 'surfaces'], [...list, { instanceId: 'peek-1', surface: 'peek', layer: 'under-peek', modality: 'passive', props: {}, openedFrom: null, focus: false, rect: null, slot: null }])
  const peek = ui.page.frameLocator('#under-peek')
  await expect(peek.locator('[data-peek-rail] button')).toHaveCount(3)

  await host(ui, ['settings', 'global', 'beta.peekReader'], true)
  const reader = peek.getByRole('button', { name: 'Reader' })
  await expect(reader).toHaveAttribute('aria-pressed', 'false')
  await reader.click()
  const column = peek.locator('[data-peek-reader]')
  await expect(column).toBeVisible()
  await expect(column.getByRole('heading', { level: 1 })).toHaveText('The case for slow software')
  await expect(column).toContainText('8 min read')
  await expect.poll(() => ui.page.frame({ url: /layer=under-peek/ })?.evaluate(() => document.getAnimations().filter((a) => a.playState === 'running').length)).toBe(0)
  await ui.shot('peek-reader')
  const before = await peek.locator('.clu-reader-col').evaluate((el) => getComputedStyle(el).fontSize)
  await peek.getByRole('button', { name: 'Larger text' }).click()
  const after = await peek.locator('.clu-reader-col').evaluate((el) => getComputedStyle(el).fontSize)
  expect(parseFloat(after)).toBeGreaterThan(parseFloat(before))
  await reader.click()
  await expect(column).toHaveCount(0)
})

test('Privacy per space shows its rows in the space editor that apply at once', async ({ ui }) => {
  const space = (await state(ui)).windows[WINDOW]?.activeSpaceId ?? ''
  await ui.frameDoc().evaluate((id) => window.clu.spaces.openEditor({ spaceId: id }), space)
  await expect(ui.overlay.getByRole('dialog', { name: 'Edit Space' })).toBeVisible()
  await expect(ui.overlay.locator('[data-space-privacy]')).toHaveCount(0)
  await host(ui, ['settings', 'global', 'beta.spacePrivacy'], true)
  const group = ui.overlay.getByRole('group', { name: 'Privacy' })
  await expect(group).toBeVisible()
  // Stored but not enforced yet, so not offered.
  await expect(group.getByRole('switch', { name: 'Block third-party cookies' })).toHaveCount(0)
  await expect(group.getByRole('switch', { name: 'Allow agents' })).toHaveCount(0)
  await group.getByRole('switch', { name: 'Keep no history' }).click()
  await expect.poll(async () => (await state(ui)).spaces[space]?.privacy?.keepNoHistory).toBe(true)
  await group.getByLabel('Archive tabs after').selectOption('168')
  await expect.poll(async () => (await state(ui)).spaces[space]?.privacy?.archiveAfterHours).toBe(168)
  await ui.shot('space-privacy')
})
