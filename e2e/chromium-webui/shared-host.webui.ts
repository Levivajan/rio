// The ui:fake harness itself: the frame and overlay WebUIs share the harness page's FakeHost however late its script runs.
import { expect, harnessTest } from './fixture'

const test = harnessTest('shared-host')

test('the WebUIs share one host when the harness script arrives late', async ({ page, errors }) => {
  await page.route('**/*.js', async (route) => {
    if (route.request().frame() === page.mainFrame()) await new Promise((done) => setTimeout(done, 500))
    await route.continue()
  })
  await page.goto('/')
  // The click runs in the frame; the popover shows in the overlay only when both talk to the same host.
  await page.frameLocator('#frame').locator('.clu-space-new').click()
  await expect(page.frameLocator('#overlay').locator('[data-surface="menu-popover"] .clu-menu-popover')).toBeVisible()
  expect(errors).toEqual([])
})
