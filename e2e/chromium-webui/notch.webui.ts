// The notch (beta.notchCommandBar, beta.notchNowPlaying): the overlay WebUI as the notch panel's document, opened here
// as the browser opens it (chrome://clu-overlay/?layer=top&host=notch&part=...) in an iframe sized like the panel.
// The command bar session the browser opened for the notch shows inside the black rim and not in the window's own
// overlay; now playing shows the pill and, when the panel grows, the card that drives the tab.
import type { Page } from '@playwright/test'
import type { CluState } from '../../src/shared/state'
import { expect, harnessTest, state, WINDOW } from './fixture'

const test = harnessTest('notch')

const host = (page: Page, path: string[], value: unknown) =>
  page.evaluate(([p, v]) => (window as unknown as { cluFakeHost: { edit(path: string[], value: unknown): void } }).cluFakeHost.edit(p as string[], v), [path, value] as const)

// CluWindowState::OpenCommandBarInNotch marks the session's surface for the notch ("host": "notch" in its props).
async function markForNotch(page: Page, s: CluState) {
  const surfaces = s.windows[WINDOW]?.overlay.surfaces ?? []
  expect(surfaces.some((i) => i.surface === 'command')).toBe(true)
  const marked = surfaces.map((i) => (i.surface === 'command' ? { ...i, props: { ...(i.props as object), host: 'notch' } } : i))
  await host(page, ['windows', WINDOW, 'overlay', 'surfaces'], marked)
}

// The panel's view at the top center of the screen, as CluNotchController places it.
const openPanel = (page: Page, query: string, width: number, height: number) =>
  page.evaluate(
    ([q, w, h]) => {
      const frame = document.createElement('iframe')
      frame.id = 'notch'
      frame.title = 'Rio notch'
      frame.src = `./overlay/index.html?${q}`
      frame.style.cssText = `position:fixed;top:0;left:50%;transform:translateX(-50%);width:${w}px;height:${h}px;border:0;z-index:100;background:transparent`
      document.body.append(frame)
    },
    [query, width, height] as const
  )

const resizePanel = (page: Page, width: number, height: number) =>
  page.evaluate(([w, h]) => {
    const frame = document.getElementById('notch') as HTMLIFrameElement
    frame.style.width = `${w}px`
    frame.style.height = `${h}px`
  }, [width, height] as const)

test('the chord session shows in the notch rim and Escape closes it', async ({ ui }) => {
  await ui.frameDoc().evaluate(() => window.clu.command.open({ mode: 'new-tab' }))
  await markForNotch(ui.page, await state(ui))
  await openPanel(ui.page, 'layer=top&host=notch&part=command&notch=1', 600, 460)

  const notch = ui.page.frameLocator('#notch')
  await expect(notch.locator('.clu-notch-command[data-notch="true"] .clu-notch-rim')).toBeVisible()
  const input = notch.locator('.clu-notch-command [data-surface="command"] input')
  await expect(input).toBeVisible()
  // The window's own overlay leaves the session to the panel.
  await expect(ui.overlay.locator('[data-surface="command"]')).toHaveCount(0)
  const rim = await notch.locator('.clu-notch-rim').boundingBox()
  if (!rim) throw new Error('no rim')
  expect(Math.round(rim.y)).toBe(0)
  await expect(notch.locator('.clu-notch-rim')).toHaveCSS('background-color', 'rgb(0, 0, 0)')
  await input.fill('stripe')
  await notch.locator('.clu-notch-rim').evaluate((el) => Promise.all(el.getAnimations().map((a) => a.finished)))
  await ui.shot('command-from-notch')

  await input.press('Escape')
  await expect(notch.locator('[data-surface="command"]')).toHaveCount(0)
  await expect.poll(async () => (await state(ui)).windows[WINDOW]?.command ?? null).toBeNull()
})

test('without a notch the bar drops from the top center with no rim drawn', async ({ ui }) => {
  await ui.frameDoc().evaluate(() => window.clu.command.open({ mode: 'new-tab' }))
  await markForNotch(ui.page, await state(ui))
  await openPanel(ui.page, 'layer=top&host=notch&part=command&notch=0', 600, 460)
  const notch = ui.page.frameLocator('#notch')
  await expect(notch.locator('.clu-notch-command[data-notch="false"] [data-surface="command"] input')).toBeVisible()
  await expect(notch.locator('.clu-notch-rim')).toHaveCSS('background-color', 'rgba(0, 0, 0, 0)')
  await ui.shot('command-notchless')
})

test('now playing sits beside the notch and its card drives the tab', async ({ ui }) => {
  const s = await state(ui)
  const tabId = s.windows[WINDOW]?.activeTabId ?? Object.keys(s.tabs)[0]
  if (!tabId) throw new Error('no tab')
  await host(ui.page, ['tabs', tabId, 'mediaPlaying'], true)
  await host(ui.page, ['tabs', tabId, 'audible'], true)
  await host(ui.page, ['tabs', tabId, 'title'], 'Midnight City')
  await host(ui.page, ['windows', WINDOW, 'mediaTabId'], tabId)
  await host(ui.page, ['tabs', tabId, 'mediaPosition'], { positionMs: 61_000, durationMs: 214_000, rate: 0, at: Date.now() })
  // CluNotchController names the tab it picked, so a pause from the card keeps it while other seeded tabs play.
  await openPanel(ui.page, `layer=top&host=notch&part=now-playing&pw=273&ph=32&tab=${tabId}`, 273, 32)

  const notch = ui.page.frameLocator('#notch')
  const pill = notch.locator('.clu-notch-pill')
  await expect(pill).toBeVisible()
  await expect(notch.locator('.clu-notch-wave')).toHaveAttribute('data-playing', 'true')
  await expect(notch.getByRole('region', { name: 'Now playing' })).toHaveCount(0)
  await ui.shot('now-playing-pill')

  // CluNotchController grows the panel under the pointer.
  await resizePanel(ui.page, 400, 266)
  const card = notch.getByRole('region', { name: 'Now playing' })
  await expect(card).toBeVisible()
  await expect(card).toContainText('Midnight City')
  const box = await pill.boundingBox()
  if (!box) throw new Error('no pill')
  expect(Math.round(box.width)).toBe(273)
  // The card springs open; the shot waits for it to settle.
  await card.evaluate((el) => Promise.all(el.getAnimations().map((a) => a.finished)))
  await expect(card).toHaveCSS('background-color', 'rgb(0, 0, 0)')
  await expect(card).toHaveCSS('opacity', '1')
  await ui.shot('now-playing-card')

  // The scrubber shows where the tab is and seeks it on release.
  const scrubber = notch.getByRole('slider', { name: 'Playback position' })
  await expect(scrubber).toHaveValue('61000')
  await expect(card).toContainText('1:01')
  await expect(card).toContainText('3:34')
  await scrubber.focus()
  await ui.page.keyboard.press('ArrowRight')
  await expect.poll(async () => (await state(ui)).tabs[tabId]?.mediaPosition?.positionMs ?? 0).toBe(62_000)

  await notch.getByRole('button', { name: 'Pause' }).click()
  await expect(notch.getByRole('button', { name: 'Play' })).toBeVisible()
  await notch.getByRole('button', { name: 'Picture in picture' }).click()
  await expect.poll(async () => (await state(ui)).tabs[tabId]?.pip ?? null).toBe('manual')

  await resizePanel(ui.page, 273, 32)
  await expect(card).toHaveCount(0)
})
