// In the ui:fake harness, with New features (beta) > Let agents use Rio on: an agent's request shows one sheet at the
// bottom of the sidebar, a held tab gets the soft ring and the agent's name, the URL pill gets the ring and Stop, and a
// sensitive page shows the pause card. With the switch off none of it shows.
import { expect, harnessTest, state, WINDOW } from './fixture'

const test = harnessTest('chromium-beta-agent')

type Host = { cluFakeHost: { edit(path: string[], value: unknown): void; calls: { name: string; payload?: unknown }[] } }
const REQUEST = '00000000-0000-4000-8000-0000000000d1'
const SPACE = '00000000-0000-4000-8000-0000000000c1'

test('the approval sheet, the ring, Stop and the pause card follow the switch', async ({ ui }) => {
  const tabId = (await state(ui)).windows[WINDOW]?.activeTabId
  expect(tabId).toBeTruthy()
  const agent = {
    request: { id: REQUEST, client: 'Claude Code', spaceId: SPACE, spaceName: 'Work', from: '/tmp/tool in Terminal', newCaller: true },
    holds: { [tabId as string]: { client: 'Claude Code', paused: null, action: null } },
    sessions: []
  }
  await ui.page.evaluate((a) => (window as unknown as Host).cluFakeHost.edit(['agent'], a), agent)
  // Off by default: nothing shows.
  await expect(ui.frame.getByRole('alertdialog')).toHaveCount(0)
  await expect(ui.frame.locator('[data-agent="stop"]')).toHaveCount(0)

  await ui.page.evaluate(() => (window as unknown as Host).cluFakeHost.edit(['settings', 'global', 'beta.agentControl'], true))
  const sheet = ui.frame.getByRole('alertdialog', { name: 'Claude Code wants to use Work' })
  await expect(sheet).toBeVisible({ timeout: 5000 })
  await expect(ui.frame.locator(`.clu-tab-row[data-tab-id="${tabId}"] [data-agent="label"]`)).toHaveText("Claude Code", { timeout: 5000 })
  await expect(ui.frame.locator('.clu-url-pill[data-agent="held"] [data-agent="stop"]')).toBeVisible({ timeout: 5000 })
  await expect.poll(() => sheet.evaluate((el) => getComputedStyle(el).opacity)).toBe('1')
  // Who is really asking, and that it is not the program allowed before under that name.
  await expect(sheet).toContainText('From /tmp/tool in Terminal')
  await expect(sheet.locator('[data-agent="new"]')).toHaveText('Not the Claude Code you allowed before.')
  // Stop stays clear of the pill's hidden buttons, so a click lands on it.
  await ui.shot('agent-request')

  await sheet.getByRole('button', { name: 'Allow', exact: true }).click()
  await ui.frame.locator('[data-agent="stop"]').click()
  const calls = await ui.page.evaluate(() => (window as unknown as Host).cluFakeHost.calls.map((c) => c.name))
  expect(calls).toContain('agent.decide')
  expect(calls).toContain('agent.stop')

  await ui.page.evaluate(
    ([id]) => (window as unknown as Host).cluFakeHost.edit(['agent'], { request: null, holds: { [id as string]: { client: 'Claude Code', paused: 'purchase', pauseId: '00000000-0000-4000-8000-0000000000e1', action: 'click', target: 'click "Place order" (e4) on shop.example' } }, sessions: [] }),
    [tabId]
  )
  const pause = ui.frame.getByRole('alertdialog', { name: 'Agent paused' })
  await expect(pause).toContainText('Claude Code paused before a purchase.')
  await expect(pause).toContainText('Wants to click "Place order" (e4) on shop.example.')
  await expect.poll(() => pause.evaluate((el) => getComputedStyle(el).opacity)).toBe('1')
  await ui.shot('agent-pause')
})

test('while an agent works the sidebar says what it does and on which tab, with Stop; a handoff waits for Done', async ({ ui }) => {
  const s = await state(ui)
  const active = s.windows[WINDOW]?.activeTabId as string
  const other = Object.values(s.tabs).find((t) => t.id !== active && t.title)
  expect(other).toBeTruthy()
  const session = '00000000-0000-4000-8000-0000000000e7'
  const edit = (path: string[], value: unknown) => ui.page.evaluate(([p, v]) => (window as unknown as Host).cluFakeHost.edit(p as string[], v), [path, value] as const)
  await edit(['settings', 'global', 'beta.agentControl'], true)
  await edit(['agent', 'working'], [{ sessionId: session, client: 'Claude Code', tabId: other?.id, text: 'Filling in a field', paused: false }])
  const card = ui.frame.getByRole('group', { name: 'Claude Code is using Rio' })
  await expect(card.locator('[data-agent="doing"]')).toHaveText('Filling in a field')
  // Who and what fit the sidebar's default width, uncut.
  expect(await card.locator('.clu-agent-work-name').evaluate((el) => el.scrollWidth <= el.clientWidth)).toBe(true)
  await expect(card.locator('[data-agent="working-tab"]')).toBeVisible()
  // The agent works behind the person: nothing it does changes the tab in front.
  expect((await state(ui)).windows[WINDOW]?.activeTabId).toBe(active)
  await ui.shot('agent-working')
  await card.getByRole('button', { name: 'Stop Claude Code' }).click()
  await expect
    .poll(() => ui.page.evaluate(() => (window as unknown as Host).cluFakeHost.calls.filter((c) => c.name === 'agent.stopSession').map((c) => c.payload)))
    .toEqual([{ sessionId: session }])

  await edit(['agent', 'working'], [{ sessionId: session, client: 'Claude Code', tabId: active, text: 'Waiting for you', paused: true }])
  await edit(['agent', 'holds'], { [active]: { client: 'Claude Code', paused: 'handoff', pauseId: '00000000-0000-4000-8000-0000000000e1', action: 'handoff', target: 'Sign in to the shop, then press Done' } })
  const handoff = ui.frame.getByRole('alertdialog', { name: 'Agent needs you' })
  await expect(handoff).toContainText('“Sign in to the shop, then press Done”')
  await expect(handoff.getByRole('button')).toHaveText(['Stop', 'Done'])
  await expect(card).toHaveCount(0)
  await expect.poll(() => handoff.evaluate((el) => getComputedStyle(el).opacity)).toBe('1')
  await ui.shot('agent-handoff')
})

test('Settings > Agents shows the exact change before Rio is added, and takes it out again', async ({ ui }) => {
  await ui.page.setViewportSize({ width: 684, height: 622 })
  await ui.page.goto('/settings/#agents')
  const agents = ui.page.getByRole('list', { name: 'Agents on this Mac' })
  await expect(agents.getByRole('button', { name: 'Remove Rio from Codex' })).toBeVisible()
  await agents.getByRole('button', { name: 'Add Rio to Claude Code' }).click()
  const change = agents.getByRole('figure', { name: '~/.claude.json' })
  await expect(change).toContainText('"command": "/Applications/Rio.app/Contents/Helpers/rio"')
  await ui.shot('settings-agents-change')
  await agents.getByRole('button', { name: 'Make This Change' }).click()
  await expect(agents.getByRole('status')).toHaveText('New Claude Code sessions can use Rio.')
  await agents.getByRole('button', { name: 'Remove Rio from Claude Code' }).click()
  await agents.getByRole('button', { name: 'Remove Rio', exact: true }).click()
  await expect(agents.getByRole('button', { name: 'Add Rio to Claude Code' })).toBeVisible()
  // The lower half: spaces, then the notes.
  const space = ui.page.getByRole('list', { name: 'Spaces agents may ask to use' }).getByRole('switch').first()
  await space.click()
  await expect(space).toHaveAttribute('aria-checked', 'false')
  await ui.page.getByRole('list', { name: 'What agents noted about sites' }).scrollIntoViewIfNeeded()
  await ui.shot('settings-agents-spaces')
})

test('the sheet shows over the open Library and follows Rio\'s theme, not the system\'s', async ({ ui }) => {
  const tabId = (await state(ui)).windows[WINDOW]?.activeTabId
  await ui.page.evaluate(() => (window as unknown as Host).cluFakeHost.edit(['settings', 'global', 'beta.agentControl'], true))
  await ui.frameDoc().evaluate(() => window.clu.archive.open({}))
  await expect(ui.frame.locator('.clu-library')).toBeVisible({ timeout: 5000 })
  const agent = {
    request: { id: REQUEST, client: 'Claude Code', spaceId: SPACE, spaceName: 'Work', from: '/tmp/tool in Terminal', newCaller: true },
    holds: { [tabId as string]: { client: 'Claude Code', paused: null, action: null } },
    sessions: []
  }
  await ui.page.evaluate((a) => (window as unknown as Host).cluFakeHost.edit(['agent'], a), agent)
  const sheet = ui.frame.getByRole('alertdialog', { name: 'Claude Code wants to use Work' })
  await expect(sheet).toBeVisible({ timeout: 5000 })
  await expect.poll(() => sheet.evaluate((el) => getComputedStyle(el).opacity)).toBe('1')
  await ui.shot('agent-library-light')
  const light = await sheet.evaluate((el) => getComputedStyle(el).color)
  // A dark tint, as ThemeBackground sets it: the dark set on the root and no light-tint ink of its own.
  await ui.frameDoc().evaluate(() => {
    document.documentElement.dataset.theme = 'dark'
    document.documentElement.style.removeProperty('--ink')
  })
  await expect.poll(() => sheet.evaluate((el) => getComputedStyle(el).color)).toBe('rgb(242, 242, 247)')
  expect(light).not.toBe('rgb(242, 242, 247)')
  await ui.shot('agent-library-dark')
})
