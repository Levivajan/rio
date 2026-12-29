// Advanced's foot row and the AI tab's links: the three buttons with
// Export Data at the right end and the line each answer leaves, the broom inline in Tidy Tabs' line, and the two
// links opening the tab that goes with their feature. Shots in light and dark under $CLU_SHOTS_DIR/g-advanced-1113.
import { mkdirSync } from 'node:fs'
import { join } from 'node:path'
import type { Locator, Page } from '@playwright/test'
import { expect, harnessTest, shotsDir, type Harness } from './fixture'

const LABEL = 'g-advanced-1113'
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

const box = async (l: Locator) => {
  const b = await l.boundingBox()
  if (!b) throw new Error('not laid out')
  return b
}

async function shot(page: Page, name: string): Promise<void> {
  mkdirSync(SHOTS, { recursive: true })
  await page.evaluate(() => Promise.all(document.getAnimations().map((a) => a.finished.catch(() => null))))
  await page.screenshot({ path: join(SHOTS, `${name}.png`) })
}

for (const mode of ['light', 'dark'] as const) {
  test(`Advanced (${mode}): the three buttons, Export Data at the right end, and what each says`, async ({ ui }) => {
    const page = await open(ui, 'advanced', mode)
    const row = page.locator('.clu-sw-buttons')
    await row.scrollIntoViewIfNeeded()
    await expect(row.getByRole('button')).toHaveText(['More Settings…', 'Reset Translated-site Prompts', 'Export Data'])
    const rowBox = await box(row)
    const exportBox = await box(row.getByRole('button', { name: 'Export Data' }))
    expect(Math.round(exportBox.x + exportBox.width)).toBe(Math.round(rowBox.x + rowBox.width))
    for (const name of ['Reset Translated-site Prompts', 'Export Data']) {
      expect((await box(row.getByRole('button', { name }))).height).toBe(24)
    }
    await row.getByRole('button', { name: 'Reset Translated-site Prompts' }).click()
    await expect(page.locator('.clu-sw-buttons-note')).toHaveText('Translate will offer again on every site.')
    await row.getByRole('button', { name: 'Export Data' }).click()
    await expect(page.locator('.clu-sw-buttons-note')).toHaveText('Saved “Rio Data Export.md” to Downloads.')
    await page.mouse.move(0, 617)
    await shot(page, `advanced-buttons-${mode}`)
  })

  test(`AI features (${mode}): the broom inline in Tidy Tabs and the two links, each opening its tab`, async ({ ui }) => {
    const page = await open(ui, 'ai', mode)
    const tidy = page.locator('[data-feature="ai.tidyTabs"] .clu-sw-feature-line')
    const broom = tidy.getByRole('img', { name: 'broom' })
    await expect(broom).toBeVisible()
    // On the line, between "Press the" and "icon".
    const lineBox = await box(tidy)
    const broomBox = await box(broom)
    expect(broomBox.y).toBeGreaterThanOrEqual(lineBox.y)
    expect(broomBox.height).toBe(13)
    const instant = page.locator('[data-feature="ai.instantLinks"]').getByRole('link', { name: 'Pick the search engine in Profiles.' })
    const peek = page.locator('[data-feature="ai.hoverPreviews"]').getByRole('link', { name: 'Peek' })
    await expect(instant).toBeVisible()
    await expect(peek).toBeVisible()
    expect(await instant.evaluate((a) => getComputedStyle(a).color)).toBe(mode === 'light' ? 'rgb(144, 174, 229)' : 'rgb(65, 99, 147)')
    await shot(page, `ai-links-${mode}`)
    await instant.click()
    await expect(page.getByRole('tab', { name: 'Profiles' })).toHaveAttribute('aria-selected', 'true')
    await page.getByRole('tab', { name: 'New features (beta)' }).click()
    await page.locator('[data-feature="ai.hoverPreviews"]').getByRole('link', { name: 'Peek' }).click()
    await expect(page.getByRole('tab', { name: 'Links' })).toHaveAttribute('aria-selected', 'true')
  })
}
