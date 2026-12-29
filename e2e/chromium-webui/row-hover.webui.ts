// A sidebar row keeps its hover for as long as the pointer is on it, through state publishes from the
// browser (a new row, a title change) and through the frame's view losing the pointer for a moment (a native widget
// taking its events), for folders, tabs in folders, pinned and Today rows. Shots go to $CLU_SHOTS_DIR/row-hover.
import type { Locator } from '@playwright/test'
import { expect, harnessTest, type Harness } from './fixture'

const test = harnessTest('row-hover')
const FOLDER = '00000000-0000-4000-8000-000400000001'

type HostCall = { name: string; payload?: unknown }
const peeks = (ui: Harness) =>
  ui.page.evaluate(() =>
    (window as unknown as { cluFakeHost: { calls: HostCall[] } }).cluFakeHost.calls.filter((c) => c.name === 'folders.peek').map((c) => c.payload as { folderId: string | null; rect?: unknown; held?: boolean })
  )

/** The hover fill the row draws, read off a row hovered for real. */
const fill = (row: Locator) => row.evaluate((el) => getComputedStyle(el).backgroundColor)

async function center(row: Locator) {
  const b = await row.boundingBox()
  if (!b) throw new Error('not laid out')
  return { x: b.x + b.width / 2, y: b.y + b.height / 2 }
}

/** State publishes while the pointer rests: a new Today row and a renamed row (`title` names the row it renames). */
async function publish(ui: Harness, n: number, nodeId: string) {
  await ui.frameDoc().evaluate(
    async ({ n, nodeId }) => {
      await window.clu.tabs.create({ url: `https://publish-${n}.test/`, activate: false })
      await window.clu.tabs.rename({ nodeId, title: `Renamed ${n}` })
    },
    { n, nodeId }
  )
}

/** A tab row by id, so a row created by a publish never stands in for it. */
const byId = async (ui: Harness, l: Locator) => ui.frame.locator(`.clu-tab-row[data-tab-id="${await l.getAttribute('data-tab-id')}"]`)

test('folder, child, pinned and Today rows stay hovered, on the same node, through state publishes', async ({ ui }) => {
  await ui.frameDoc().evaluate(() => window.clu.tabs.create({ url: 'https://today-row.test/', activate: false }))
  const child = await byId(ui, ui.frame.locator('.clu-tab-row[aria-level="2"]').first())
  const childId = (await child.getAttribute('data-tab-id')) as string
  const rows: [string, Locator][] = [
    ['folder', ui.frame.locator(`.clu-folder-row[data-folder-id="${FOLDER}"]`)],
    ['child', child],
    ['today', await byId(ui, ui.frame.locator('.clu-tab-row:not([data-active="true"])').last())]
  ]
  const pinned = ui.frame.locator('.clu-tab-row[aria-level="1"]:not([data-active="true"])').first()
  if ((await pinned.count()) > 0) rows.push(['pinned', await byId(ui, pinned)])
  await ui.page.mouse.move(900, 400)
  const rest = await fill(ui.frame.locator(`.clu-folder-row[data-folder-id="${FOLDER}"]`))
  let n = 0
  for (const [name, row] of rows) {
    await row.scrollIntoViewIfNeeded()
    const at = await center(row)
    await ui.page.mouse.move(at.x, at.y)
    await expect.poll(() => row.evaluate((el) => el.matches(':hover')), { message: name }).toBe(true)
    const id = name === 'folder' ? childId : ((await row.getAttribute('data-tab-id')) as string)
    const hovered = await fill(row)
    expect(hovered, name).not.toBe(rest)
    await row.evaluate((el) => ((el as unknown as { held: boolean }).held = true))
    for (let i = 0; i < 3; i++) await publish(ui, ++n, id)
    await expect.poll(() => row.evaluate((el) => (el as unknown as { held?: boolean }).held === true && el.matches(':hover')), { message: name }).toBe(true)
    expect(await fill(row), name).toBe(hovered)
    await ui.shot(`row-${name}-after-publish`)
  }
})

test('a collapsed folder keeps its hover and its popover when the view loses the pointer on it, until the pointer moves off', async ({ ui }) => {
  await ui.frameDoc().evaluate((folderId) => window.clu.folders.setCollapsed({ folderId, collapsed: true }), FOLDER)
  const row = ui.frame.locator(`.clu-folder-row[data-folder-id="${FOLDER}"]`)
  await expect(row).toHaveAttribute('data-collapsed', 'true')
  await ui.page.mouse.move(900, 400)
  const rest = await fill(row)
  const at = await center(row)
  await ui.page.mouse.move(at.x, at.y)
  await expect.poll(async () => (await peeks(ui)).some((p) => p.folderId === FOLDER && p.rect)).toBe(true)
  const hovered = await fill(row)
  // What Blink sends when a native widget takes the pointer's events: a leave with the pointer still on the row.
  await row.evaluate((el) => {
    const r = el.getBoundingClientRect()
    const p = { clientX: r.x + r.width / 2, clientY: r.y + r.height / 2, relatedTarget: null }
    el.dispatchEvent(new PointerEvent('pointerout', { ...p, bubbles: true }))
    el.dispatchEvent(new PointerEvent('pointerleave', p))
  })
  await expect(row).toHaveAttribute('data-hover-held', '')
  await publish(ui, 1, (await ui.frame.locator('.clu-tab-row').first().getAttribute('data-tab-id')) as string)
  // Well past the popover's close delay (FOLDER_PEEK.closeMs, 250 ms): no close was asked for.
  await ui.frameDoc().evaluate(() => new Promise((r) => setTimeout(r, 600)))
  expect((await peeks(ui)).filter((p) => p.folderId === null || p.held === false)).toEqual([])
  await expect(row).toHaveAttribute('data-hover-held', '')
  // The held look is the hover's, even with :hover gone.
  const child = ui.frame.locator('.clu-tab-row:not([data-active="true"])').last()
  const heldFill = await child.evaluate((el) => {
    el.setAttribute('data-hover-held', '')
    const c = getComputedStyle(el).backgroundColor
    el.removeAttribute('data-hover-held')
    return c
  })
  expect(heldFill).toBe(hovered)
  await ui.shot('row-folder-held')
  // The pointer moves off: the hold ends and the popover is asked to close.
  await ui.page.mouse.move(900, 400)
  await expect(row).not.toHaveAttribute('data-hover-held', '')
  await expect.poll(async () => (await peeks(ui)).some((p) => p.folderId === null)).toBe(true)
  expect(await fill(row)).toBe(rest)
})

test('a row whose pointer really leaves drops its hover at once', async ({ ui }) => {
  const row = ui.frame.locator('.clu-tab-row:not([data-active="true"])').first()
  const at = await center(row)
  await ui.page.mouse.move(at.x, at.y)
  await expect.poll(() => row.evaluate((el) => el.matches(':hover'))).toBe(true)
  await ui.page.mouse.move(900, 400)
  await expect.poll(() => row.evaluate((el) => el.matches(':hover'))).toBe(false)
  await expect(row).not.toHaveAttribute('data-hover-held', '')
})
