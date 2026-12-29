// Tab groups and containers in the sidebar over the FakeBridge: how a group and a
// container mark look in both modes, collapsing, renaming, dragging a tab in and out and a whole group with a real
// pointer, and the settings window's containers. The browser side is clu_unittests CluTabTreeGroups*, CluContainers* and
// clu_browsertests CluContainers*, CluTabGroups*.
import type { Page } from '@playwright/test'
import { expect, harnessTest, state, tab, type Harness } from './fixture'

const test = harnessTest('x-groups')
const HOME = '00000000-0000-4000-8000-000300000001'
const TRIP = '00000000-0000-4000-8000-000600000001'
const SPEC = '00000000-0000-4000-8000-000600000002'

const open = async (ui: Harness) => {
  await ui.page.goto('/?groups=1')
  await expect(ui.frame.locator(`[data-group-id="${TRIP}"]`)).toBeVisible()
}
const row = (ui: Harness, n: number) => ui.frame.locator(`nav.clu-sidebar [data-tab-id="${tab(n)}"]`)
const header = (ui: Harness, id: string) => ui.frame.locator(`nav.clu-sidebar [data-group-id="${id}"]`)
const center = async (l: ReturnType<typeof row>) => {
  const b = await l.boundingBox()
  if (!b) throw new Error('not drawn')
  return { x: b.x + b.width / 2, y: b.y + b.height / 2, box: b }
}
const drag = async (page: Page, from: { x: number; y: number }, to: { x: number; y: number }) => {
  await page.mouse.move(from.x, from.y)
  await page.mouse.down()
  await page.mouse.move(from.x, from.y + 8, { steps: 3 })
  await page.mouse.move(to.x, to.y, { steps: 8 })
}
const setMode = (page: Page, value: string) => page.evaluate((v) => window.clu.settings.set({ key: 'appearance.mode', scope: 'global', value: v }), value)

for (const mode of ['light', 'dark'] as const) {
  test(`groups and containers (${mode})`, async ({ ui }) => {
    await open(ui)
    await ui.frameDoc().evaluate((v) => window.clu.settings.set({ key: 'appearance.mode', scope: 'global', value: v }), mode)
    await expect(header(ui, TRIP)).toHaveAttribute('aria-expanded', 'true')
    await expect(header(ui, SPEC)).toHaveAttribute('aria-expanded', 'false')
    await expect(row(ui, 10)).toHaveCount(0)
    await expect(row(ui, 22).getByLabel('In container Work')).toBeVisible()
    await ui.shot(`sidebar-${mode}`)
  })
}

test('a click closes and opens a group, and its menu renames it in place', async ({ ui }) => {
  await open(ui)
  await header(ui, TRIP).click()
  // The active tab stays in view; the other one goes.
  await expect(row(ui, 22)).toHaveCount(0)
  await expect(row(ui, 21)).toBeVisible()
  await header(ui, TRIP).click()
  await expect(row(ui, 22)).toBeVisible()
  await header(ui, TRIP).dblclick()
  const field = header(ui, TRIP).getByRole('textbox')
  await field.fill('Lisbon')
  await ui.shot('rename')
  await ui.page.keyboard.press('Enter')
  await expect.poll(async () => (await state(ui)).groups[TRIP]?.name).toBe('Lisbon')
})

test('a tab dragged between two tabs of a group joins it, and dragged past its end leaves', async ({ ui }) => {
  await open(ui)
  const from = await center(row(ui, 20))
  const last = await center(row(ui, 22))
  await drag(ui.page, from, { x: last.x, y: last.box.y + 4 })
  await ui.shot('drag-into-group')
  await ui.page.mouse.up()
  await expect.poll(async () => (await state(ui)).tabs[tab(20)]?.groupId).toBe(TRIP)
  await expect(row(ui, 20)).toHaveAttribute('aria-level', '2')

  // The first row under the group takes it out again.
  const s = await state(ui)
  const today = s.spaces[HOME]?.today ?? []
  const after = today.find((id, i) => i > today.indexOf(tab(22)) && !s.tabs[id]?.groupId)
  const below = await center(ui.frame.locator(`nav.clu-sidebar [data-tab-id="${after}"]`))
  await drag(ui.page, await center(row(ui, 20)), { x: below.x, y: below.box.y + below.box.height - 4 })
  await ui.page.mouse.up()
  await expect.poll(async () => (await state(ui)).tabs[tab(20)]?.groupId).toBeNull()
})

test('a group dragged by its header moves whole', async ({ ui }) => {
  await open(ui)
  const today = (await state(ui)).spaces[HOME]?.today ?? []
  const lastId = today.at(-1) ?? ''
  const end = await center(ui.frame.locator(`nav.clu-sidebar [data-tab-id="${lastId}"]`))
  await drag(ui.page, await center(header(ui, TRIP)), { x: end.x, y: end.box.y + end.box.height - 3 })
  await expect(ui.frame.locator('[data-drag-ghost] [data-group-color="purple"] .clu-group-dot')).toBeVisible()
  await ui.shot('drag-group')
  await ui.page.mouse.up()
  await expect.poll(async () => (await state(ui)).spaces[HOME]?.today.slice(-2)).toEqual([tab(21), tab(22)])
  expect((await state(ui)).tabs[tab(21)]?.groupId).toBe(TRIP)
})

for (const mode of ['light', 'dark'] as const) {
  test(`settings: containers of a profile (${mode})`, async ({ ui }) => {
    const { page } = ui
    await page.goto('/settings/#profiles')
    const card = page.getByRole('region', { name: 'Containers' })
    await expect(card).toBeVisible()
    if (mode === 'dark') await setMode(page, 'dark')
    await card.getByRole('button', { name: 'Add Container' }).click()
    await expect(card.getByRole('textbox', { name: 'Name of Container 1' })).toBeVisible()
    await card.getByRole('textbox', { name: 'Name of Container 1' }).fill('Client')
    await page.keyboard.press('Enter')
    await expect(card.getByRole('textbox', { name: 'Name of Client' })).toBeVisible()
    await card.getByRole('textbox', { name: 'Site', exact: true }).fill('https://www.client.example/login')
    await card.getByRole('button', { name: 'Add', exact: true }).click()
    await expect(card.getByText('client.example', { exact: true })).toBeVisible()
    await card.scrollIntoViewIfNeeded()
    await ui.shot(`settings-${mode}`)
    await card.getByRole('button', { name: 'Remove Client', exact: true }).click()
    await expect(card.getByRole('alertdialog')).toContainText('Remove Client and delete its cookies')
    await card.getByRole('button', { name: 'Remove', exact: true }).first().click()
    await expect(card.getByRole('textbox', { name: 'Name of Client' })).toHaveCount(0)
  })
}
