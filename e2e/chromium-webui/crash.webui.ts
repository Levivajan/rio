// The crash card in the frame WebUI over the FakeBridge: after an unexpected quit (`?crashed=1`) it shows in the
// update card's slot above the footer; Report opens the bug form with the versions filled in as a new tab; Show crash
// report shows only when the crashed run left a report; Dismiss hides the card. The browser side is clu_browsertests CluCrashNotice*. Screenshots go to $CLU_SHOTS_DIR/chromium-b89-ui.
import { expect, harnessTest, state } from './fixture'

const test = harnessTest('chromium-b89-ui')

type HostCall = { name: string; result: { ok: boolean; value?: unknown } }
const hostCalls = (ui: { page: import('@playwright/test').Page }, name: string) =>
  ui.page.evaluate((n) => (window as unknown as { cluFakeHost: { calls: HostCall[] } }).cluFakeHost.calls.filter((c) => c.name === n).map((c) => c.result), name)

test('a clean exit shows no crash card', async ({ ui }) => {
  await expect(ui.frame.locator('nav.clu-sidebar')).toBeVisible()
  await expect(ui.frame.locator('[data-crash-report]')).toHaveCount(0)
  expect((await state(ui)).app.crashNotice.show).toBe(false)
})

test('after an unexpected quit the crash card reports with the versions and dismisses', async ({ ui }) => {
  await ui.page.goto('/?crashed=1')
  const card = ui.frame.getByRole('region', { name: 'Rio quit unexpectedly' })
  await expect(card).toContainText('Rio quit unexpectedly')
  // The update card's slot: between the tab list and the footer, inside the sidebar.
  const [box, footer, sidebar] = await Promise.all([
    card.boundingBox(),
    ui.frame.locator('footer.clu-footer').boundingBox(),
    ui.frame.locator('nav.clu-sidebar').boundingBox()
  ])
  expect(box && footer && box.y + box.height <= footer.y + 1).toBe(true)
  expect(box && sidebar && box.x >= sidebar.x && box.x + box.width <= sidebar.x + sidebar.width).toBe(true)
  await ui.shot('crash-card')

  await card.getByRole('button', { name: 'Report', exact: true }).click()
  await expect.poll(() => hostCalls(ui, 'platform.reportProblem')).toEqual([{ ok: true, value: { status: 'opened' } }])
  const s = await state(ui)
  const urls = Object.values(s.tabs).map((t) => t.url)
  const form = urls.find((u) => u.startsWith('https://github.com/Levivajan/rio/issues/new?template=bug_report.yml&'))
  expect(form).toBeDefined()
  const fields = new URL(form ?? '').searchParams
  expect(fields.get('version')).toBe(s.app.version)
  expect(fields.get('macos')).toMatch(/^macOS \d+/)

  await card.getByRole('button', { name: 'Show crash report' }).click()
  await expect.poll(() => hostCalls(ui, 'platform.showCrashReport')).toEqual([{ ok: true, value: null }])

  await card.getByRole('button', { name: 'Dismiss' }).click()
  await expect(ui.frame.locator('[data-crash-report]')).toHaveCount(0)
  expect((await state(ui)).app.crashNotice.show).toBe(false)
  await ui.shot('crash-card-dismissed')
})

test('a crash that left no crash report offers Report without Show crash report', async ({ ui }) => {
  await ui.page.goto('/?crashed=no-report')
  const card = ui.frame.getByRole('region', { name: 'Rio quit unexpectedly' })
  await expect(card.getByRole('button', { name: 'Report', exact: true })).toBeVisible()
  await expect(card.getByRole('button', { name: 'Show crash report' })).toHaveCount(0)
  expect((await state(ui)).app.crashNotice).toEqual({ show: true, report: false })
  await ui.shot('crash-card-no-report')
})
