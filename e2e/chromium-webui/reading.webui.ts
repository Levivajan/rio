// Reader and page translation in the harness: the pill's buttons at rest and on hover, both
// panels, the menu's commands and the settings, with the state changes CluReadingPage publishes. The page itself is
// Chromium's, so what is drawn in it is checked on page/reading.js below, in a real document.
import { existsSync, readFileSync } from 'node:fs'
import { resolve } from 'node:path'
import { atRest, expect, harnessTest, state, tab, WINDOW, type Harness } from './fixture'

const test = harnessTest('x-reader')

async function start(ui: Harness): Promise<void> {
  await ui.page.goto('/?reading=1&extensions=1')
  await expect(ui.frame.locator('[data-translate-button="offer"]')).toBeVisible()
}
/** The frame's own motion, over (a hidden harness view never finishes its animations, so only the frame is asked). */
async function settled(ui: Harness): Promise<void> {
  await ui.frameDoc().evaluate(() => Promise.all(document.getAnimations().filter((a) => a.effect?.getTiming().iterations !== Infinity).map((a) => a.finished.catch(() => null))))
}
const run = (ui: Harness, id: string) => ui.frameDoc().evaluate((c) => window.clu.commands.run({ id: c }), id)

test('the offer shows at rest at the pill’s end; the sidebar’s hover brings the others and never moves it', async ({ ui }) => {
  await start(ui)
  await ui.page.mouse.move(900, 500)
  await settled(ui)
  const translate = ui.frame.locator('[data-translate-button]')
  const reader = ui.frame.locator('[data-reader-button]')
  const pill = await ui.frame.locator('.clu-url-pill').boundingBox()
  const rest = await translate.boundingBox()
  await expect(reader).toHaveCSS('opacity', '0')
  expect(Math.round((pill?.x ?? 0) + (pill?.width ?? 0) - (rest?.x ?? 0) - (rest?.width ?? 0))).toBeLessThanOrEqual(7)
  await ui.shot('pill-rest')
  await ui.frame.locator('.clu-url-host').hover({ position: { x: 12, y: 12 } })
  await expect(reader).toHaveCSS('opacity', '1')
  await settled(ui)
  // It stays under a pointer on its way to it.
  expect(await translate.boundingBox()).toEqual(rest)
  const boxes = await ui.frame.locator('.clu-url-pill .clu-icon-button').evaluateAll((all) => all.map((b) => b.getBoundingClientRect()).map((r) => [r.left, r.right]).sort((a, b) => (a[0] ?? 0) - (b[0] ?? 0)))
  expect(boxes).toHaveLength(4)
  for (let i = 1; i < boxes.length; i++) expect(boxes[i]?.[0] ?? 0).toBeGreaterThanOrEqual(boxes[i - 1]?.[1] ?? 0)
  await ui.shot('pill-hover')
})

test('Reader turns on from the button, stays in sight, and its look panel saves', async ({ ui }) => {
  await start(ui)
  await ui.frame.locator('.clu-url-host').hover({ position: { x: 12, y: 12 } })
  await ui.frame.getByRole('button', { name: 'Show Reader' }).click()
  await ui.page.mouse.move(900, 500)
  const on = ui.frame.getByRole('button', { name: 'Close Reader' })
  await expect(on).toHaveAttribute('aria-pressed', 'true')
  await expect(on).toHaveCSS('opacity', '1')
  await settled(ui)
  await ui.shot('reader-on')
  await on.click({ button: 'right' })
  const panel = ui.overlay.getByRole('dialog', { name: 'Reader text and colors' })
  await expect(panel).toBeVisible()
  await panel.getByRole('radio', { name: 'Sepia' }).click()
  await panel.getByRole('button', { name: 'Larger text' }).click()
  await expect(panel.getByRole('status')).toHaveText('20')
  await atRest(panel)
  await ui.shot('reader-look')
  await ui.page.keyboard.press('Escape')
  await expect(panel).toHaveCount(0)
  await run(ui, 'reader.toggle')
  await expect(ui.frame.getByRole('button', { name: 'Show Reader' })).toBeAttached()
})

test('translates from the panel, shows the original again, and says so when the Mac lacks a language', async ({ ui }) => {
  await start(ui)
  await ui.frame.locator('[data-translate-button]').click()
  const panel = ui.overlay.getByRole('dialog', { name: 'Translate page' })
  await expect(panel.getByRole('combobox', { name: 'From' })).toHaveValue('fr')
  await atRest(panel)
  await ui.shot('translate-offer')
  await panel.getByRole('button', { name: 'Translate' }).click()
  await expect(ui.frame.locator('[data-translate-button="translated"]')).toBeVisible()
  await settled(ui)
  await ui.shot('translate-done')
  await panel.getByRole('combobox', { name: 'To' }).selectOption('ja')
  await panel.getByRole('button', { name: 'Translate' }).click()
  await expect(panel.getByRole('button', { name: 'Open System Settings' })).toBeVisible()
  await atRest(panel)
  await ui.shot('translate-not-installed')
  await run(ui, 'translate.original')
  // The page can still be translated, so its button stays.
  await expect(ui.frame.locator('[data-translate-button="offer"]')).toBeVisible()
})

test('dark panels', async ({ ui }) => {
  await start(ui)
  await ui.frameDoc().evaluate(() => window.clu.settings.set({ key: 'appearance.mode', scope: 'global', value: 'dark' }))
  await run(ui, 'translate.page')
  await expect(ui.overlay.getByRole('dialog', { name: 'Translate page' })).toBeVisible()
  await atRest(ui.overlay.getByRole('dialog'))
  await ui.shot('translate-dark')
  await ui.page.keyboard.press('Escape')
  await expect(ui.overlay.getByRole('dialog')).toHaveCount(0)
  await run(ui, 'reader.look')
  await expect(ui.overlay.getByRole('dialog', { name: 'Reader text and colors' })).toBeVisible()
  await atRest(ui.overlay.getByRole('dialog'))
  await ui.shot('reader-look-dark')
})

test('the commands say so on a page with no article', async ({ ui }) => {
  await ui.frameDoc().evaluate((tabId) => window.clu.tabs.activate({ tabId }), tab(1))
  await run(ui, 'reader.toggle')
  await expect.poll(async () => (await state(ui)).windows[WINDOW]?.toasts.at(-1)?.text).toBe('Reader found no article on this page')
})

test('settings: Reader’s look and the translation rules', async ({ ui }) => {
  await ui.page.setViewportSize({ width: 684, height: 900 })
  await ui.page.goto('/settings/#advanced')
  const heading = ui.page.getByRole('heading', { name: 'Reader', exact: true })
  await heading.scrollIntoViewIfNeeded()
  await expect(ui.page.getByRole('group', { name: 'Translation rules' })).toBeVisible()
  await heading.evaluate((h) => h.scrollIntoView({ block: 'start' }))
  await ui.shot('settings')
  await ui.page.getByRole('button', { name: 'Remove: Never translate German' }).click()
  await expect(ui.page.getByText('Never translate German')).toHaveCount(0)
})

// page/reading.js as the browser injects it, on a document of our own.
const SCRIPT = resolve('out/webui/overlay/page/reading.js')
const PARAS = Array.from({ length: 8 }, (_, i) => `<p id="p${i}">Paragraph ${i + 1}. The harbor was quiet before the first boats came in, and <a href="/tides">the tide tables</a> said it would stay so until noon. The gulls had the whole pier to themselves.</p>`).join('')
const ARTICLE = `<h2>Before noon</h2>${PARAS}<blockquote><p>Nobody hurries a tide.</p></blockquote><pre><code>low  06:12  0.4 m\nhigh 12:31  3.9 m</code></pre><p>See <a href="#p0">the first paragraph</a>.</p>`

test('page/reading.js: Reader covers the page, Escape leaves it as it was, and each theme reads well', async ({ ui }) => {
  test.skip(!existsSync(SCRIPT), 'needs npm run build:webui')
  const page = ui.page
  await page.setViewportSize({ width: 1100, height: 760 })
  await page.route('**/article', (r) => r.fulfill({ contentType: 'text/html', body: `<!doctype html><title>Harbor News</title><body style="background:#ffd"><nav>Menu</nav><article>${ARTICLE}</article>` }))
  await page.goto('/article')
  await page.evaluate(readFileSync(SCRIPT, 'utf8'))
  const before = await page.evaluate(() => document.documentElement.outerHTML)
  type Api = { show(d: () => unknown, look: unknown): boolean; readerEvent(): Promise<{ kind: string }> }
  const show = (look: unknown) =>
    page.evaluate(([content, l]) => (globalThis as unknown as { __rioReading: Api }).__rioReading.show(() => ({ title: 'The harbor before noon', byline: 'Ana Reis', siteName: 'Harbor News', content }), l), [ARTICLE, look] as const)
  for (const theme of ['light', 'sepia', 'dark']) {
    expect(await show({ font: theme === 'dark' ? 'sans' : 'serif', size: 20, width: 'medium', theme })).toBe(true)
    await ui.shot(`page-${theme}`)
  }
  const event = page.evaluate(() => (globalThis as unknown as { __rioReading: Api }).__rioReading.readerEvent())
  await page.keyboard.press('Escape')
  expect(await event).toEqual({ kind: 'closed' })
  expect(await page.evaluate(() => document.documentElement.outerHTML)).toBe(before)
  // The fixture reads the harness's calls afterwards.
  await page.goto('/')
})

test('page/reading.js: a translation keeps its links, reads from its own side and reaches a frame of the page', async ({ ui }) => {
  test.skip(!existsSync(SCRIPT), 'needs npm run build:webui')
  const page = ui.page
  await page.setViewportSize({ width: 900, height: 560 })
  const words: Record<string, string> = {
    'Harbor tides': 'المد والجزر في الميناء',
    'Read the tide tables before you sail.': 'اقرأ جداول المد قبل أن تبحر.',
    'the tide tables': 'جداول المد',
    'Bring a rope': 'أحضر حبلا',
    'Ask at the pier': 'اسأل عند الرصيف',
    'Notes of the harbor master': 'ملاحظات مدير الميناء'
  }
  const css = '<style>body{font:18px/1.6 system-ui;margin:32px}nav{display:flex;gap:12px}iframe{width:100%;height:90px;border:1px solid #ccc}</style>'
  await page.route('**/tides', (r) => r.fulfill({ contentType: 'text/html', body: `<!doctype html><html lang="en"><title>Tides</title>${css}<nav><b>1</b><b>2</b></nav><h1>Harbor tides</h1><p>Read <a href="/t">the tide tables</a> before you sail.</p><ul><li>Bring a rope</li><li>Ask at the pier</li></ul><iframe src="/notes"></iframe>` }))
  await page.route('**/notes', (r) => r.fulfill({ contentType: 'text/html', body: `<!doctype html>${css}<p>Notes of the harbor master</p>` }))
  await page.goto('/tides')
  await page.evaluate(readFileSync(SCRIPT, 'utf8'))
  type Api = { collect(to: string): { texts: string[] }; apply(out: Record<string, string>): number; restore(): void }
  const before = await page.evaluate(() => document.documentElement.outerHTML)
  const asked = await page.evaluate((table) => {
    const api = (globalThis as unknown as { __rioReading: Api }).__rioReading
    const { texts } = api.collect('en>ar')
    api.apply(Object.fromEntries(texts.map((t, i) => [String(i), table[t] ?? ''])))
    return texts
  }, words)
  expect([...asked].sort()).toEqual(Object.keys(words).sort())
  await expect(page.getByRole('link')).toHaveText('جداول المد')
  await expect(page.locator('p')).toHaveText('اقرأ جداول المد قبل أن تبحر.')
  await expect(page.frameLocator('iframe').locator('p')).toHaveCSS('direction', 'rtl')
  await expect(page.locator('html')).toHaveCSS('direction', 'ltr')
  await ui.shot('page-arabic')
  await page.evaluate(() => (globalThis as unknown as { __rioReading: Api }).__rioReading.restore())
  expect(await page.evaluate(() => document.documentElement.outerHTML)).toBe(before)
  await page.goto('/')
})
