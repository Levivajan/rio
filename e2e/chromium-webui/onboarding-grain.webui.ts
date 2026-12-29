// Onboarding's Pick a look shows the grain the space will have. The takeover's backdrop is the space as the
// frame draws it (stops and the grain layer) and the swatches wear the same grain; turning the grain dial repaints both
// at once, in light and in dark. Screenshots go to $CLU_SHOTS_DIR/chromium-onboard-grain.
import { mkdirSync } from 'node:fs'
import { join } from 'node:path'
import { grainAlpha } from '../../src/renderer/ui/theme/grain'
import { expect, harnessTest, shotsDir, state, WINDOW } from './fixture'

const test = harnessTest('chromium-onboard-grain')
const shot = (name: string) => {
  mkdirSync(shotsDir('chromium-onboard-grain'), { recursive: true })
  return join(shotsDir('chromium-onboard-grain'), `${name}.png`)
}

test('onboarding: the look step shows the chosen grain on its backdrop and swatches, at once, in light and dark', async ({ ui }) => {
  await ui.page.goto('/?onboarding=1&arc=0')
  const onboarding = ui.page.frameLocator('#frame').locator('.clu-ob')
  await onboarding.getByRole('button', { name: 'Get started' }).click()
  await expect(onboarding).toHaveAttribute('data-step', 'look')
  const spaceId = (await state(ui)).windows[WINDOW]?.activeSpaceId
  if (!spaceId) throw new Error('no space')
  const grain = onboarding.locator('.clu-ob-bg > .clu-theme-grain')
  const swatch = onboarding.getByRole('button', { name: 'Brand 2' })
  const opacity = async () => Number(await grain.evaluate((el) => getComputedStyle(el).opacity))
  const swatchGrain = async () => swatch.evaluate((el) => {
    const s = getComputedStyle(el, '::after')
    return { opacity: Number(s.opacity), image: s.backgroundImage.startsWith('url("data:image/png') }
  })
  const backdrop = async () => onboarding.locator('.clu-ob-bg').evaluate((el) => getComputedStyle(el).backgroundImage)
  await expect(grain).toHaveCSS('background-image', /^url\("data:image\/png/)
  expect((await swatchGrain()).image).toBe(true)

  // A color first, then the most grain from the dial's keys: the backdrop keeps the color and takes the grain.
  const start = await backdrop()
  await swatch.click()
  await expect(swatch).toHaveAttribute('aria-pressed', 'true')
  await expect.poll(backdrop).not.toBe(start)
  const colored = await backdrop()
  const dial = onboarding.getByRole('slider', { name: 'Grain' })
  await dial.focus()
  await ui.page.keyboard.press('End')
  await expect.poll(async () => (await state(ui)).spaces[spaceId]?.theme?.grain).toBe(1)
  await expect.poll(opacity).toBeCloseTo(grainAlpha(1), 3)
  await expect.poll(async () => (await swatchGrain()).opacity).toBeCloseTo(grainAlpha(1), 3)
  expect(await backdrop()).toBe(colored)
  await ui.page.screenshot({ path: shot('look-grain-full-light') })

  // The least grain: both drop to the window's floor at once.
  await ui.page.keyboard.press('Home')
  await expect.poll(opacity).toBeCloseTo(grainAlpha(0), 3)
  await expect.poll(async () => (await swatchGrain()).opacity).toBeCloseTo(grainAlpha(0), 3)

  // Dark: the stops change with the mode, the grain stays the space's.
  await ui.page.keyboard.press('End')
  await onboarding.getByRole('radio', { name: 'Dark' }).click()
  await expect.poll(async () => (await state(ui)).app.appearance.resolved).toBe('dark')
  await expect.poll(backdrop).not.toBe(colored)
  await expect.poll(opacity).toBeCloseTo(grainAlpha(1), 3)
  await expect.poll(async () => (await swatchGrain()).opacity).toBeCloseTo(grainAlpha(1), 3)
  await ui.page.screenshot({ path: shot('look-grain-full-dark') })
})
