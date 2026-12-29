// A Blank Window in the ui:fake harness: the sidebar has the window's own tabs under its name, with none of the
// profile's favorites, pins or spaces.
import { expect, harnessTest, state, WINDOW } from './fixture'

const test = harnessTest('blank-window')

type Host = { cluFakeHost: { edit(path: string[], value: unknown): void } }

test('lists its own tabs and nothing of the spaces', async ({ ui }) => {
  const s = await state(ui)
  const spaceId = s.windows[WINDOW]?.activeSpaceId as string
  const today = s.spaces[spaceId]?.today.slice(0, 3) ?? []
  expect(today.length).toBeGreaterThan(0)
  await ui.page.evaluate(
    ([win, space, tabs, color]) => {
      const host = (window as unknown as Host).cluFakeHost
      host.edit(['spaces', space as string], { ...(color as object), name: 'Blank Window', icon: { kind: 'letter' }, color: 'slate', accent: '#8e8e93', theme: null, ephemeral: true, pinned: [], today: tabs })
      host.edit(['spaceOrder'], [space])
      host.edit(['windows', win as string, 'blank'], true)
    },
    [WINDOW, spaceId, today, s.spaces[spaceId]] as const
  )
  await expect(ui.frame.locator('.clu-sidebar[data-mode="blank"]')).toBeVisible()
  await expect(ui.frame.locator('[data-space-header]')).toHaveText('Blank Window')
  await expect(ui.frame.locator('.clu-tab-row[data-tab-id]')).toHaveCount(today.length)
  await expect(ui.frame.locator('.clu-favorites')).toHaveCount(0)
  await expect(ui.frame.locator('.clu-space-switcher')).toHaveCount(0)
  await expect(ui.frame.locator('[data-clear-today]')).toHaveCount(0)
  // The rows the edit took away fade out first; a real Blank Window never had them.
  await expect.poll(() => ui.frame.locator('.clu-sidebar').evaluate((el) => el.getAnimations({ subtree: true }).filter((a) => a.playState === 'running' && a.effect?.getTiming().iterations !== Infinity).length)).toBe(0)
  await ui.shot('blank-window')
})
