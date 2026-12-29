// Settings rows as the built WebUIs show them: the
// settings search, General's When Rio opens, Advanced's Memory, Ads and trackers and My filters, a key per pinned tab, and
// the sidebar's empty space with and without the window drag. The strip and its sidebar row are in extensions.webui.ts.
// Shots under $CLU_SHOTS_DIR/settings-rows.
import { mkdirSync } from 'node:fs'
import { join } from 'node:path'
import type { Page } from '@playwright/test'
import { expect, harnessTest, shotsDir, type Harness } from './fixture'

const LABEL = 'settings-rows'
const test = harnessTest(LABEL)
const SHOTS = shotsDir(LABEL)

async function open(ui: Harness, tab: string, mode: 'light' | 'dark'): Promise<Page> {
  const page = ui.page
  await page.setViewportSize({ width: 684, height: 618 })
  await page.goto(`/settings/#${tab}`)
  await expect(page.getByRole('tab', { selected: true })).toBeVisible()
  if (mode === 'dark') {
    await page.evaluate(() => window.clu.settings.set({ key: 'appearance.mode', scope: 'global', value: 'dark' }))
    await expect(page.locator('html')).toHaveAttribute('data-theme', 'dark')
  }
  await page.mouse.move(0, 617)
  return page
}

async function shot(page: Page, name: string): Promise<void> {
  mkdirSync(SHOTS, { recursive: true })
  await page.evaluate(() => Promise.all(document.getAnimations().map((a) => a.finished.catch(() => null))))
  await page.screenshot({ path: join(SHOTS, `${name}.png`) })
}

const setting = (page: Page, key: string) =>
  page.evaluate(async (k) => {
    const r = await window.clu.state.get()
    return r.ok ? r.value.settings.global[k] : undefined
  }, key)

for (const mode of ['light', 'dark'] as const) {
  test(`search (${mode}): ⌘F, a word that is on no label, and Return go to the row on its tab`, async ({ ui }) => {
    const page = await open(ui, 'general', mode)
    await page.keyboard.press('Meta+f')
    const field = page.getByRole('combobox', { name: 'Search settings' })
    await expect(field).toBeFocused()
    await field.fill('consent')
    await expect(page.getByRole('option')).toHaveText([/Hide cookie banners/])
    await shot(page, `search-${mode}`)
    await page.keyboard.press('Enter')
    await expect(page.getByRole('tab', { selected: true })).toHaveText('Advanced')
    await expect(page.getByRole('switch', { name: 'Hide cookie banners' })).toBeInViewport()
    await expect(page.getByRole('switch', { name: 'Hide cookie banners' })).toBeFocused()
    await shot(page, `blocker-${mode}`)
  })

  test(`General (${mode}): When Rio opens`, async ({ ui }) => {
    const page = await open(ui, 'general', mode)
    const heading = page.getByRole('heading', { name: 'When Rio opens' })
    await expect(heading).toBeVisible()
    await page.getByRole('switch', { name: 'Start on a new tab' }).click()
    expect(await setting(page, 'general.startOnNewTab')).toBe(true)
    await page.mouse.move(0, 617)
    await shot(page, `general-${mode}`)
  })

  test(`Advanced (${mode}): My filters saves what it can use and names the line it cannot`, async ({ ui }) => {
    const page = await open(ui, 'advanced', mode)
    const box = page.getByRole('textbox', { name: 'My filters' })
    await box.scrollIntoViewIfNeeded()
    await box.fill('ads.example.com\n/regex/\nexample.com##.newsletter')
    await expect(page.getByText('2 filters in use. Rio can’t use line 2.')).toBeVisible()
    await shot(page, `my-filters-${mode}`)
    await box.press('Meta+Enter')
    await expect(page.getByRole('button', { name: 'Save', exact: true })).toBeDisabled()
    expect(await setting(page, 'blocking.myFilters')).toMatchObject({ text: 'ads.example.com\n/regex/\nexample.com##.newsletter', rules: [{ condition: { requestDomains: ['ads.example.com'] } }] })
    // The box never makes the pane scroll sideways.
    expect(await page.evaluate(() => { const b = document.querySelector('main.clu-sw-body') as HTMLElement; return b.scrollWidth <= b.clientWidth })).toBe(true)
  })
}

test('Advanced: the top of the pane, and Memory', async ({ ui }) => {
  const page = await open(ui, 'advanced', 'light')
  await shot(page, 'advanced-top-light')
  await page.getByRole('combobox', { name: 'Put unused tabs to sleep' }).scrollIntoViewIfNeeded()
  await shot(page, 'advanced-memory-light')
})

test('Shortcuts: pinned tabs and favorites have rows of their own', async ({ ui }) => {
  const page = await open(ui, 'shortcuts', 'light')
  const heading = page.getByText('Pinned Tabs', { exact: true })
  await heading.scrollIntoViewIfNeeded()
  await expect(heading).toBeVisible()
  await shot(page, 'shortcuts-pinned-light')
})

test('the sidebar’s empty space moves the window unless Advanced says no', async ({ ui }) => {
  const region = () => ui.frame.locator('nav.clu-sidebar').evaluate(() => [...document.querySelectorAll('.clu-frame, .clu-frame *')].filter((el) => getComputedStyle(el).getPropertyValue('-webkit-app-region') === 'drag').length)
  const on = await region()
  expect(on).toBeGreaterThan(0)
  await ui.frameDoc().evaluate(() => window.clu.settings.set({ key: 'window.dragBySidebar', scope: 'global', value: false }))
  await expect(ui.frame.locator('.clu-frame')).toHaveAttribute('data-sidebar-drag', 'off')
  expect(await region()).toBeLessThan(on)
})
