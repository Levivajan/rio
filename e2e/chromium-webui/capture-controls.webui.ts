// In the ui:fake harness: Capture with Background's
// dialog, the filter lists and watched pages of Settings, and the signs a page can put in the toolbar and in a Peek.
// Screenshots go to $CLU_SHOTS_DIR/capture-controls.
import { mkdirSync } from 'node:fs'
import { join } from 'node:path'
import { expect, harnessTest, shotsDir, state, WINDOW } from './fixture'

const test = harnessTest('capture-controls')
const shot = (name: string) => {
  mkdirSync(shotsDir('capture-controls'), { recursive: true })
  return join(shotsDir('capture-controls'), `${name}.png`)
}
type FakeHost = { cluFakeHost: { edit(path: string[], value: unknown): void } }

test('capture with background: the dialog previews each choice and Copy closes it', async ({ ui }) => {
  await ui.frameDoc().evaluate(() => window.clu.commands.run({ id: 'page.captureFramed' }))
  const dialog = ui.overlay.getByRole('dialog', { name: 'Capture with Background' })
  await expect(dialog.getByRole('img', { name: 'The capture as it will be copied' })).toBeVisible()
  await ui.shot('capture-site')
  await dialog.getByRole('radio', { name: 'Color', exact: true }).check()
  await dialog.getByRole('switch', { name: 'Add “Captured with Rio”' }).click()
  await expect(dialog.getByRole('slider', { name: 'Color' })).toBeVisible()
  await expect(dialog.getByRole('switch')).toBeChecked()
  await ui.shot('capture-color')
  await dialog.getByRole('button', { name: 'Copy' }).click()
  await expect(dialog).toHaveCount(0)
  expect((await state(ui)).settings.global['capture.frame']).toEqual({ background: 'color', hue: 225, mark: true })
})

test('settings: filter lists are picked or added by address, and watched pages are listed', async ({ ui }) => {
  await ui.page.goto('/settings/#advanced')
  const lists = ui.page.getByRole('region', { name: 'Filter lists' })
  await lists.getByRole('combobox', { name: 'Add a well-known list' }).selectOption({ label: 'EasyList Germany (German)' })
  await expect(lists.getByText(/^4,212 filters, from/)).toBeVisible()
  await lists.getByRole('textbox', { name: 'Address of a list' }).fill('lists.example/missing.txt')
  await lists.getByRole('button', { name: 'Add', exact: true }).click()
  await expect(lists.getByText('Rio can’t read this address, or it’s no filter list.')).toBeVisible()
  await lists.scrollIntoViewIfNeeded()
  await ui.page.screenshot({ path: shot('filter-lists') })
  const watched = ui.page.getByRole('list', { name: 'Watched pages' })
  await watched.scrollIntoViewIfNeeded()
  await expect(watched.getByText('Desk lamp')).toBeVisible()
  await ui.page.screenshot({ path: shot('watched-pages') })
})

test('a site that reloads without cache draws two arrows, and pinned extensions follow the icon style', async ({ ui }) => {
  await ui.page.goto('/?extensions=1')
  await expect(ui.frame.locator('nav.clu-sidebar')).toBeVisible()
  const set = (path: string[], value: unknown) => ui.page.evaluate(([p, v]) => (window as unknown as FakeHost).cluFakeHost.edit(p as string[], v), [path, value] as const)
  const s = await state(ui)
  const active = s.windows[WINDOW]?.activeTabId ?? ''
  await set(['tabs', active, 'ignoreCache'], true)
  await expect(ui.frame.getByRole('button', { name: 'Reload without cache' })).toBeVisible()
  await ui.shot('reload-without-cache')
  await ui.page.mouse.move(130, 25)
  await expect(ui.frame.locator('[data-pinned-actions]')).toHaveCSS('opacity', '1')
  for (const style of ['gray', 'letter'] as const) {
    await set(['settings', 'global', 'extensions.iconStyle'], style)
    await ui.shot(`extension-icons-${style}`)
  }
})

test('a pop-up a Peek held back shows its sign in the bar', async ({ ui }) => {
  const set = (path: string[], value: unknown) => ui.page.evaluate(([p, v]) => (window as unknown as FakeHost).cluFakeHost.edit(p as string[], v), [path, value] as const)
  const list = (await state(ui)).windows[WINDOW]?.overlay.surfaces ?? []
  await set(['windows', WINDOW, 'peek'], { seq: 1, url: 'https://example.org/', host: 'example.org', title: 'Example', favicon: null, canGoBack: false, canGoForward: false, loading: false, originRect: { x: 400, y: 120, width: 120, height: 20 }, cardRect: { x: 340, y: 60, width: 820, height: 640 }, summary: null, blockedPopups: [{ id: 1, url: 'https://pay.example.com/' }] })
  await set(['windows', WINDOW, 'overlay', 'surfaces'], [...list, { instanceId: 'peek-1', surface: 'peek', layer: 'under-peek', modality: 'passive', props: {}, openedFrom: null, focus: false, rect: null, slot: null }])
  const bar = ui.page.frameLocator('#under-peek').locator('[data-peek-bar]')
  await expect(bar.getByRole('button', { name: /pop-up/i })).toBeVisible()
  await ui.shot('peek-blocked-popup')
})

test('settings: a search engine is added on Rio’s own page and offered in the picker', async ({ ui }) => {
  const page = ui.page
  await page.goto('/settings/#profiles')
  const form = page.getByRole('form', { name: 'Add a search engine' })
  await form.getByRole('textbox', { name: 'Name of the search engine' }).fill('Harbor Docs')
  await form.getByRole('textbox', { name: 'Address of the search engine' }).fill('https://docs.harbor.test/?q=%s')
  await form.getByRole('button', { name: 'Add search engine' }).click()
  await expect(page.getByRole('button', { name: 'Remove Harbor Docs' })).toBeEnabled()
  await page.screenshot({ path: shot('search-engines') })
  await page.getByRole('combobox', { name: 'Search engine' }).selectOption({ label: 'Harbor Docs' })
  await expect(page.getByRole('button', { name: 'Remove Harbor Docs' })).toBeDisabled()
})

test('settings: dark websites with a site kept light, and what the sidebar and the command bar show', async ({ ui }) => {
  await ui.page.goto('/settings/#advanced')
  const dark = ui.page.getByRole('region', { name: 'Dark websites' })
  await dark.getByRole('switch', { name: 'Show websites dark' }).click()
  await dark.getByRole('textbox', { name: 'Site to keep light' }).fill('https://www.example.com/page')
  await dark.getByRole('button', { name: 'Keep Light' }).click()
  await expect(dark.getByRole('button', { name: /^Remove / })).toHaveCount(1)
  await ui.page.getByRole('switch', { name: 'Show the player in the sidebar' }).click()
  await expect(ui.page.getByRole('switch', { name: 'Player in the space’s color' })).toBeDisabled()
  await dark.scrollIntoViewIfNeeded()
  await ui.page.screenshot({ path: shot('dark-websites') })
})

test('a closed folder lists its loaded tabs or shows its sites’ icons, the player takes the space’s color, a site stays light', async ({ ui }) => {
  const set = (path: string[], value: unknown) => ui.page.evaluate(([p, v]) => (window as unknown as FakeHost).cluFakeHost.edit(p as string[], v), [path, value] as const)
  const s = await state(ui)
  const folder = Object.values(s.folders).find((f) => f.children.some((c) => c.kind === 'tab'))
  if (!folder) throw new Error('the harness has no folder with tabs')
  const inside = folder.children.flatMap((c) => (c.kind === 'tab' ? [c.id] : []))
  const icon = (color: string) => `data:image/svg+xml,${encodeURIComponent(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16"><rect width="16" height="16" rx="4" fill="${color}"/></svg>`)}`
  for (const [i, id] of inside.entries()) await set(['tabs', id, 'favicon'], icon(['#d33', '#36c', '#2a7'][i % 3] ?? '#888'))
  await set(['folders', folder.id, 'collapsed'], true)
  await set(['windows', WINDOW, 'mediaTabId'], Object.keys(s.tabs)[0])
  await set(['settings', 'global', 'folders.siteIcons'], true)
  await set(['settings', 'global', 'player.spaceColor'], true)
  const row = ui.frame.locator(`[data-folder-id="${folder.id}"]`)
  await expect(row.locator('.clu-folder-icons img').first()).toBeVisible()
  await ui.shot('folder-icons-player-color')
  for (const id of inside) await set(['tabs', id, 'lifecycle'], 'live')
  await expect(ui.frame.locator(`[data-tab-id="${inside[0]}"]`)).toHaveCount(0)
  await set(['settings', 'global', 'folders.loadedTabs'], true)
  for (const id of inside) await expect(ui.frame.locator(`[data-tab-id="${id}"]`)).toBeVisible()
  await set(['settings', 'global', 'pages.darkWebsites'], true)
  await set(['tabs', s.windows[WINDOW]?.activeTabId ?? '', 'site'], 'code.example.com')
  // The pill's buttons show while the pointer is over the sidebar.
  await ui.page.mouse.move(130, 25)
  await ui.frame.locator('[data-site-controls-button]').click()
  const light = ui.overlay.locator('[data-keep-light]')
  await light.click({ timeout: 5000 })
  await expect(light).toHaveAttribute('data-keep-light', 'on')
  await ui.shot('folder-loaded-keep-light')
})
