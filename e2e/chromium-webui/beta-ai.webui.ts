// Features of the New features (beta) tab in the fake harness, light and dark: Skills in the command bar
// (beta.skills), the Ask this page row under the find bar (beta.askOnPage) and the Tidy Tabs preview (ai.tidyTabs).
// The fake host stands in for the on-device model. Screenshots go to $CLU_SHOTS_DIR/beta-ai/.
import { mkdirSync } from 'node:fs'
import { join } from 'node:path'
import { expect, harnessTest, shotsDir, state, WINDOW, type Harness } from './fixture'

const LABEL = 'beta-ai'
const test = harnessTest(LABEL)
const SHOTS = shotsDir(LABEL)
type Mode = 'light' | 'dark'

const host = (ui: Harness, path: string[], value: unknown) =>
  ui.page.evaluate(([p, v]) => (window as unknown as { cluFakeHost: { edit(path: string[], value: unknown): void } }).cluFakeHost.edit(p as string[], v), [path, value] as const)
const hostCalls = (ui: Harness, name: string) =>
  ui.page.evaluate((n) => (window as unknown as { cluFakeHost: { calls: { name: string; payload: unknown }[] } }).cluFakeHost.calls.filter((c) => c.name === n).map((c) => c.payload), name)

async function shot(ui: Harness, name: string, mode: Mode): Promise<void> {
  mkdirSync(SHOTS, { recursive: true })
  await ui.page.screenshot({ path: join(SHOTS, `${name}-${mode}.png`) })
}

async function setMode(ui: Harness, mode: Mode): Promise<void> {
  if (mode === 'light') return
  await ui.frameDoc().evaluate(() => window.clu.theme.setMode({ mode: 'dark' }))
  await expect.poll(async () => (await state(ui)).app.appearance.resolved).toBe('dark')
}

async function openBar(ui: Harness) {
  await ui.page.locator('#frame').focus()
  await ui.page.keyboard.press('Meta+t')
  const input = ui.overlay.getByRole('combobox')
  await expect(input).toBeFocused()
  return input
}

for (const mode of ['light', 'dark'] as const) {
  test(`skills (${mode}): a slash lists them only with the switch on; Return answers in the bar`, async ({ ui }) => {
    await setMode(ui, mode)
    let input = await openBar(ui)
    await input.pressSequentially('/')
    await expect(ui.overlay.locator('.clu-cmd-row[data-group="skills"]')).toHaveCount(0)
    await ui.page.keyboard.press('Escape')
    await expect(ui.overlay.locator('[data-surface="command"]')).toHaveCount(0)

    await host(ui, ['settings', 'global', 'beta.skills'], true)
    input = await openBar(ui)
    await input.pressSequentially('/')
    const skills = ui.overlay.locator('.clu-cmd-row[data-group="skills"]')
    await expect(skills).toHaveText([/Summarize page/, /Extract emails and names/, /Translate selection/, /Turn into a checklist/, /New Skill…/])
    await expect(skills.first().locator('.clu-cmd-skill-via')).toHaveText('ChatGPT')
    await shot(ui, 'skills-list', mode)
    await input.press('Enter')
    const answer = ui.overlay.locator('[data-skill-answer]')
    await expect(answer).toContainText('Refunds are pro rata within 30 days.')
    await shot(ui, 'skills-answer', mode)
    expect((await hostCalls(ui, 'command.runSkill')).at(-1)).toMatchObject({ skillId: 'summarize' })
    // Esc leaves the answer for the list, then closes the bar.
    await input.press('Escape')
    await expect(answer).toHaveCount(0)
    await expect(skills).toHaveCount(5)
    // A long page is offered to the Ask assistant; only Return sends it, in a new tab.
    await input.press('ArrowDown')
    await input.press('Enter')
    await expect(answer).toContainText('Press Return to send its text to ChatGPT')
    expect(await hostCalls(ui, 'command.execute')).toHaveLength(0)
    await shot(ui, 'skills-handoff', mode)
    await input.press('Enter')
    await expect(ui.overlay.locator('[data-surface="command"]')).toHaveCount(0)
    const sent = (await hostCalls(ui, 'command.execute')).at(-1) as { result: { url: string }; disposition: string }
    expect(sent.disposition).toBe('new-tab')
    expect(new URL(sent.result.url).searchParams.get('q')).toContain('ana@example.test')
  })

  test(`ask this page (${mode}): the row under the find bar answers and shows the sentence`, async ({ ui }) => {
    await setMode(ui, mode)
    await host(ui, ['settings', 'global', 'beta.askOnPage'], true)
    const s = await state(ui)
    const surfaces = s.windows[WINDOW]?.overlay.surfaces ?? []
    const page = s.windows[WINDOW]?.shell.layout.pageRect ?? { x: 300, y: 10, width: 900, height: 700 }
    // The browser opens the row under the find bar (its top right corner of the page) in the hover card's passive slot,
    // without focus, so the find bar keeps typing.
    const surface = { instanceId: '00000000-0000-4000-8000-0000000000f1', surface: 'ask-page', layer: 'passive', modality: 'passive', focus: false, slot: 2, openedFrom: null, rect: { x: page.x + page.width - 342, y: page.y + 52, width: 330, height: 150 }, props: { question: 'can I get a refund on annual' } }
    await host(ui, ['windows', WINDOW, 'overlay', 'surfaces'], [...surfaces, surface])
    const row = ui.page.frameLocator('iframe.passive[data-slot="2"]').locator('[data-ask-page]')
    await expect(row).toHaveAttribute('data-ask-page', 'offer')
    await expect(row).toContainText('can I get a refund on annual')
    await shot(ui, 'ask-page-offer', mode)
    await expect(ui.overlay.locator('[data-ask-page]')).toHaveCount(0)
    // Return in the find bar: the browser bumps `go` and the row asks.
    await host(ui, ['windows', WINDOW, 'overlay', 'surfaces'], [...surfaces, { ...surface, props: { ...surface.props, go: 1 } }])
    await expect(row).toHaveAttribute('data-ask-page', 'answer')
    await expect(row).toContainText('refunded pro rata if you cancel within 30 days')
    await shot(ui, 'ask-page-answer', mode)
    await row.getByRole('button', { name: 'Show on page ↓' }).click()
    expect((await hostCalls(ui, 'command.showOnPage')).at(-1)).toEqual({ quote: 'refunded pro rata within 30 days' })
  })
}
