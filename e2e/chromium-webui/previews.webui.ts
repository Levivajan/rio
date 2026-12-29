// Hovering a pinned row on a preview site (Google Calendar here, a fake page in the FakeBridge, never a real
// account) opens the 240 x 257 live card beside the row, centered on it: the frame the browser lays the live compact
// page in, never a page snapshot. Any other site keeps the title pill.
import { expect, harnessTest } from './fixture'

const test = harnessTest('previews')

const host = (ui: { page: import('@playwright/test').Page }, path: string[], value: unknown) =>
  ui.page.evaluate(([p, v]) => (window as unknown as { cluFakeHost: { edit(path: string[], value: unknown): void } }).cluFakeHost.edit(p as string[], v), [path, value] as const)

test('a pinned Calendar row shows its live preview card beside the row', async ({ ui }) => {
  const pinned = ui.frame.locator('nav.clu-sidebar .clu-tab-row[data-tab-id]').first()
  const id = await pinned.getAttribute('data-tab-id')
  if (!id) throw new Error('no pinned row')
  await host(ui, ['tabs', id, 'url'], 'https://calendar.google.com/calendar/u/0/r/day')
  await host(ui, ['tabs', id, 'lifecycle'], 'live')
  await pinned.hover()
  const card = ui.page.frameLocator('iframe.passive[data-slot="2"]').locator('.clu-live-card')
  await expect(card).toBeVisible()
  await expect(card).toHaveAttribute('data-site', 'Google Calendar')
  await expect(card.locator('img')).toHaveCount(0)
  // The card grows from 0.76 over 100 ms; measure it once it has.
  await expect.poll(async () => Math.round((await card.boundingBox())?.width ?? 0)).toBe(240)
  const row = await pinned.boundingBox()
  const box = await card.boundingBox()
  if (!row || !box) throw new Error('no boxes')
  // At 239.6 wide, which rounds to 240, it is still 256.6 high.
  await expect.poll(async () => Math.round((await card.boundingBox())?.height ?? 0)).toBe(257)
  expect(Math.abs(box.x - (row.x + row.width) - 12.5)).toBeLessThanOrEqual(1)
  await expect.poll(async () => ((await card.boundingBox())?.y ?? 0) + 128.5 - (row.y + row.height / 2), { timeout: 2000 }).toBeLessThan(1.5)
  await ui.shot('pinned-calendar-preview')
  await ui.page.mouse.move(600, 500)
  await expect(card).toHaveCount(0)
})

// An asleep row, as every pinned row is after a relaunch, gets the same live card as a loaded one,
// centered on the row the same way.
test('an asleep pinned Calendar row opens the live card centered on the row', async ({ ui }) => {
  const pinned = ui.frame.locator('nav.clu-sidebar .clu-tab-row[data-tab-id]').first()
  const id = await pinned.getAttribute('data-tab-id')
  if (!id) throw new Error('no pinned row')
  await host(ui, ['tabs', id, 'url'], 'https://calendar.google.com/')
  await host(ui, ['tabs', id, 'lifecycle'], 'unloaded')
  await pinned.hover()
  const card = ui.page.frameLocator('iframe.passive[data-slot="2"]').locator('.clu-live-card')
  await expect(card).toBeVisible()
  await expect(card).toHaveAttribute('data-site', 'Google Calendar')
  await expect.poll(async () => Math.round((await card.boundingBox())?.width ?? 0)).toBe(240)
  const row = await pinned.boundingBox()
  if (!row) throw new Error('no row')
  await expect.poll(async () => Math.round((await card.boundingBox())?.height ?? 0)).toBe(257)
  await expect.poll(async () => Math.abs(((await card.boundingBox())?.y ?? 0) + 128.5 - (row.y + row.height / 2)), { timeout: 2000 }).toBeLessThan(1.5)
  await ui.shot('pinned-calendar-asleep-preview')
})

test('a pinned row on any other site keeps the title pill, never a page preview', async ({ ui }) => {
  const pinned = ui.frame.locator('nav.clu-sidebar .clu-tab-row[data-tab-id]').first()
  const id = await pinned.getAttribute('data-tab-id')
  if (!id) throw new Error('no pinned row')
  await host(ui, ['tabs', id, 'url'], 'https://github.com/example/repo')
  await host(ui, ['tabs', id, 'lifecycle'], 'live')
  await pinned.hover()
  await expect(ui.page.frameLocator('iframe.passive[data-slot="2"]').locator('.clu-hover-card')).toBeVisible()
  await expect(ui.page.frameLocator('iframe.passive[data-slot="2"]').locator('.clu-live-card')).toHaveCount(0)
})

// A pinned Workspace Calendar row names its account by domain, which the browser cannot read: it gets the title pill
// hung from the pointer beside its own row, never a live card and never one centered 128 above the row.
test('a pinned Calendar row whose account cannot be read keeps the title pill at the pointer', async ({ ui }) => {
  const pinned = ui.frame.locator('nav.clu-sidebar .clu-tab-row[data-tab-id]').first()
  const id = await pinned.getAttribute('data-tab-id')
  if (!id) throw new Error('no pinned row')
  await host(ui, ['tabs', id, 'url'], 'https://calendar.google.com/a/company.com/')
  await host(ui, ['tabs', id, 'lifecycle'], 'unloaded')
  await pinned.hover()
  const passive = ui.page.frameLocator('iframe.passive[data-slot="2"]')
  const pill = passive.locator('.clu-hover-card')
  await expect(pill).toBeVisible()
  await expect(passive.locator('.clu-live-card')).toHaveCount(0)
  const row = await pinned.boundingBox()
  const box = await pill.boundingBox()
  if (!row || !box) throw new Error('no boxes')
  expect(box.y).toBeGreaterThanOrEqual(row.y)
  expect(box.y).toBeLessThan(row.y + row.height + 24)
  await ui.shot('pinned-calendar-workspace-pill')
})

// A Gmail favorite's card floats on top of the sidebar, hung from the tile's lower right corner 3.5 over it (left 65,
// top 133.5 under the first tile), 239 wide. It is the mail card, never a live page: with the live title's count the
// browser publishes (titleUnread; the fake has no feed) it shows the count, and the tile's dot with it; a title with
// none gets the plain card and no dot. Moving to another tile closes it.
test('a Gmail favorite opens the mail card on top of the sidebar under the tile', async ({ ui }) => {
  const tiles = ui.frame.locator('.clu-favorites .clu-favorite[data-tab-id]')
  const id = await tiles.first().getAttribute('data-tab-id')
  if (!id) throw new Error('no favorite')
  await host(ui, ['tabs', id, 'url'], 'https://mail.google.com/mail/u/1/#inbox')
  await host(ui, ['tabs', id, 'title'], 'Posteingang (3) - test@mail.test - Gmail')
  await host(ui, ['tabs', id, 'lifecycle'], 'live')
  await host(ui, ['tabs', id, 'titleUnread'], 3)
  await host(ui, ['tabs', id, 'titleAt'], 1)
  await expect(tiles.first()).toHaveAttribute('data-unread', 'true')
  await tiles.first().hover()
  const passive = ui.page.frameLocator('iframe.passive[data-slot="2"]')
  const card = passive.locator('.clu-mail-card')
  await expect(card).toBeVisible()
  await expect(passive.locator('.clu-live-card')).toHaveCount(0)
  await expect(card).toHaveText('3 unread emails')
  await expect.poll(async () => Math.round((await card.boundingBox())?.width ?? 0)).toBe(239)
  const sidebar = await ui.frame.locator('nav.clu-sidebar').boundingBox()
  const tile = await tiles.first().locator('.clu-favorite-tile').boundingBox()
  const box = await card.boundingBox()
  if (!sidebar || !tile || !box) throw new Error('no boxes')
  expect(Math.abs(box.x - (tile.x + tile.width - 3.5))).toBeLessThanOrEqual(1.5)
  expect(Math.round(box.height)).toBe(64)
  await expect.poll(async () => Math.abs(((await card.boundingBox())?.y ?? 0) - (tile.y + tile.height - 3.5)), { timeout: 2000 }).toBeLessThan(1.5)
  // It starts inside the sidebar, over the tiles.
  expect(box.x).toBeLessThan(sidebar.x + sidebar.width)
  await ui.shot('favorite-gmail-count-card')
  if ((await tiles.count()) > 1) {
    await tiles.nth(1).hover()
    await expect(card).toHaveCount(0)
  }
  await ui.page.mouse.move(600, 500)
  await expect(card).toHaveCount(0)
  // No count in the title and no feed answer (a message view, a label, a page still loading): the plain card, never
  // a made-up "No unread emails". Only the feed's zero shows the no-mail card.
  await host(ui, ['tabs', id, 'title'], 'Re: invoice - test@mail.test - Gmail')
  await host(ui, ['tabs', id, 'titleUnread'], 0)
  await host(ui, ['tabs', id, 'titleAt'], 2)
  await expect(tiles.first()).toHaveAttribute('data-unread', 'false')
  await tiles.first().hover()
  await expect(passive.locator('.clu-hover-card')).toBeVisible()
  await expect(passive.locator('.clu-mail-card')).toHaveCount(0)
  await expect(passive.locator('.clu-mail-exhale')).toHaveCount(0)
  await ui.shot('favorite-gmail-no-feed-card')
})

// A Calendar favorite's live card floats on top of the sidebar under the tile, as Gmail's does (never
// beside the sidebar out over the page), 240 x 257 and fully inside the window.
for (const [site, url] of [['Google Calendar', 'https://calendar.google.com/calendar/u/1/r']] as const) {
  test(`A ${site} favorite opens its live card on top of the sidebar under the tile`, async ({ ui }) => {
    const tiles = ui.frame.locator('.clu-favorites .clu-favorite[data-tab-id]')
    const id = await tiles.first().getAttribute('data-tab-id')
    if (!id) throw new Error('no favorite')
    await host(ui, ['tabs', id, 'url'], url)
    await host(ui, ['tabs', id, 'lifecycle'], 'unloaded')
    await tiles.first().hover()
    const card = ui.page.frameLocator('iframe.passive[data-slot="2"]').locator('.clu-live-card')
    await expect(card).toBeVisible()
    await expect(card).toHaveAttribute('data-site', site)
    await expect.poll(async () => Math.round((await card.boundingBox())?.width ?? 0)).toBe(240)
    const sidebar = await ui.frame.locator('nav.clu-sidebar').boundingBox()
    const tile = await tiles.first().locator('.clu-favorite-tile').boundingBox()
    const view = ui.page.viewportSize()
    if (!sidebar || !tile || !view) throw new Error('no boxes')
    await expect.poll(async () => Math.abs(((await card.boundingBox())?.y ?? 0) - (tile.y + tile.height - 3.5)), { timeout: 2000 }).toBeLessThan(1.5)
    const box = await card.boundingBox()
    if (!box) throw new Error('no card')
    expect(Math.round(box.height)).toBe(257)
    expect(Math.abs(box.x - (tile.x + tile.width - 3.5))).toBeLessThanOrEqual(1.5)
    expect(box.x).toBeLessThan(sidebar.x + sidebar.width)
    expect(box.x).toBeGreaterThanOrEqual(0)
    expect(box.y).toBeGreaterThanOrEqual(0)
    expect(box.x + box.width).toBeLessThanOrEqual(view.width)
    expect(box.y + box.height).toBeLessThanOrEqual(view.height)
    await ui.shot('favorite-calendar-live-card')
    await ui.page.mouse.move(600, 500)
    await expect(card).toHaveCount(0)
  })
}

// A Calendar favorite whose account the browser cannot read has no live card, so its tile
// shows nothing on hover, like other tiles without one, never a title pill pinned at the tile's corner. The same
// tile on a readable account opens its live card.
// Google Meet has no card, so a Meet favorite shows nothing on hover either.
for (const [name, url] of [
  ['a Calendar favorite whose account cannot be read', 'https://calendar.google.com/calendar/u/0/r?authuser=1'],
  ['a Meet favorite', 'https://meet.google.com/?authuser=1']
] as const) test(`${name} shows nothing on hover`, async ({ ui }) => {
  const tiles = ui.frame.locator('.clu-favorites .clu-favorite[data-tab-id]')
  const id = await tiles.first().getAttribute('data-tab-id')
  if (!id) throw new Error('no favorite')
  await host(ui, ['tabs', id, 'url'], url)
  await host(ui, ['tabs', id, 'lifecycle'], 'unloaded')
  await tiles.first().hover()
  // Past the 230 ms hover delay by a margin, measured on the page's clock.
  const from = await ui.page.evaluate(() => performance.now())
  await expect.poll(() => ui.page.evaluate(() => performance.now()), { timeout: 3000 }).toBeGreaterThan(from + 600)
  const passive = ui.page.frameLocator('iframe.passive[data-slot="2"]')
  await expect(passive.locator('.clu-hover-card')).toHaveCount(0)
  await expect(passive.locator('.clu-live-card')).toHaveCount(0)
  const hovered = await ui.page.evaluate(
    (tabId) =>
      (window as unknown as { cluFakeHost: { calls: { name: string; payload: { tabId?: string | null } }[] } }).cluFakeHost.calls.some(
        (c) => c.name === 'tabs.hover' && c.payload.tabId === tabId
      ),
    id
  )
  expect(hovered).toBe(false)
  await ui.shot(url.includes('meet') ? 'favorite-meet-nothing' : 'favorite-calendar-unreadable-nothing')

  await ui.page.mouse.move(600, 500)
  await host(ui, ['tabs', id, 'url'], 'https://calendar.google.com/calendar/u/1/r')
  await tiles.first().hover()
  await expect(passive.locator('.clu-live-card')).toBeVisible()
})

// Gmail's card is usable. The pointer crosses from the tile onto the card and it stays;
// a message row highlights under the pointer; a click opens that message in the tile's own tab and closes the card.
// The FakeBridge's account 9 answers from a made-up feed (never anyone's mail).
test('the pointer reaches Gmail\'s card, a message highlights and opens in the tile\'s own tab', async ({ ui }) => {
  const tiles = ui.frame.locator('.clu-favorites .clu-favorite[data-tab-id]')
  const id = await tiles.first().getAttribute('data-tab-id')
  if (!id) throw new Error('no favorite')
  await host(ui, ['tabs', id, 'url'], 'https://mail.google.com/mail/u/9/#inbox')
  await host(ui, ['tabs', id, 'title'], 'Inbox (2) - fake@mail.test - Mail')
  await host(ui, ['tabs', id, 'lifecycle'], 'unloaded')
  // Asleep with no feed answer yet: its stored count lights nothing, as on its card.
  await expect(tiles.first()).toHaveAttribute('data-unread', 'false')
  await tiles.first().hover()
  const view = ui.page.locator('iframe.passive[data-slot="2"]')
  const passive = ui.page.frameLocator('iframe.passive[data-slot="2"]')
  const card = passive.locator('.clu-mail-list')
  await expect(card).toBeVisible()
  await expect(passive.locator('.clu-mail-row')).toHaveCount(2)
  // The dot draws the card's answer, the feed's 2, though the row is still asleep.
  await expect(tiles.first()).toHaveAttribute('data-unread', 'true')
  await expect.poll(async () => Math.round((await card.boundingBox())?.width ?? 0)).toBe(239)
  // Out of the tile and onto the card, in steps through the corner they share: it stays open.
  const row = passive.locator('.clu-mail-row').nth(1)
  const box = await row.boundingBox()
  if (!box) throw new Error('no row')
  await ui.page.mouse.move(box.x + box.width / 2, box.y + box.height / 2, { steps: 8 })
  await expect(card).toBeVisible()
  await expect.poll(() => row.evaluate((el) => getComputedStyle(el).backgroundColor)).not.toBe('rgba(0, 0, 0, 0)')
  await expect(passive.locator('.clu-mail-row').first()).toHaveCSS('background-color', 'rgba(0, 0, 0, 0)')
  await ui.shot('favorite-gmail-card-row-hover')
  await row.click()
  await expect(view).toHaveCount(0)
  const tab = await ui.page.evaluate((t) => (window as unknown as { cluFakeHost: { state(): { tabs: Record<string, { url: string }> } } }).cluFakeHost.state().tabs[t]?.url, id)
  expect(tab).toBe('https://mail.google.com/mail/u/9/#inbox/fake2')
  await expect(tiles.first()).toHaveAttribute('data-active', 'true')
  // Leaving the card closes it 75 ms on.
  await tiles.first().hover()
  await expect(card).toBeVisible()
  const cardBox = await card.boundingBox()
  if (!cardBox) throw new Error('no card')
  await ui.page.mouse.move(cardBox.x + 40, cardBox.y + cardBox.height / 2, { steps: 6 })
  await ui.page.mouse.move(700, 500, { steps: 4 })
  await expect(card).toHaveCount(0)
})

// Gmail's list card at 2x: the light frosted card 239 x 263 with 15 corners and a one device pixel edge, a 13 semibold
// header, 13 medium senders, 11.5 gray times, 12 gray subjects, 44 rows split by half point hairlines, 14.5 in from
// the sides. It follows the app's appearance, never the space's tint.
test('Gmail\'s list card matches the design and follows the appearance', async ({ ui }) => {
  const tiles = ui.frame.locator('.clu-favorites .clu-favorite[data-tab-id]')
  const id = await tiles.first().getAttribute('data-tab-id')
  if (!id) throw new Error('no favorite')
  await host(ui, ['app', 'appearance', 'resolved'], 'light')
  await host(ui, ['tabs', id, 'url'], 'https://mail.google.com/mail/u/9/#inbox')
  await host(ui, ['tabs', id, 'title'], 'Inbox (2) - fake@mail.test - Mail')
  await tiles.first().hover()
  const passive = ui.page.frameLocator('iframe.passive[data-slot="2"]')
  const card = passive.locator('.clu-mail-list')
  await expect(card).toBeVisible()
  await expect(card).toHaveAttribute('data-appearance', 'light')
  await expect(card).toHaveCSS('border-top-left-radius', '15px')
  await expect(card).toHaveCSS('background-color', 'rgba(249, 246, 248, 0.98)')
  const head = passive.locator('.clu-mail-head')
  await expect(head).toHaveCSS('font-size', '13px')
  await expect(head).toHaveCSS('font-weight', '600')
  await expect(head).toHaveCSS('padding-left', '14.5px')
  // The edge and the row hairlines are half a point (Blink rounds a 0.5px border up to a whole point).
  await expect(card).toHaveCSS('border-top-width', '0px')
  await expect(card).toHaveCSS('box-shadow', /0px 0px 0px 0\.5px inset/)
  await expect(passive.locator('.clu-mail-from').first()).toHaveCSS('font-size', '13px')
  await expect(passive.locator('.clu-mail-from').first()).toHaveCSS('font-weight', '500')
  await expect(passive.locator('.clu-mail-time').first()).toHaveCSS('font-size', '11.5px')
  await expect(passive.locator('.clu-mail-subject').first()).toHaveCSS('font-size', '12px')
  await expect(passive.locator('.clu-mail-subject').first()).toHaveCSS('color', 'rgb(108, 91, 91)')
  await expect.poll(async () => Math.round((await passive.locator('.clu-mail-row').first().boundingBox())?.height ?? 0)).toBe(44)
  // Two rows: 6 + 30 + 2 x 44 + 7.
  await expect.poll(async () => (await card.boundingBox())?.height ?? 0).toBe(131)
  expect((await card.boundingBox())?.width).toBe(239)
  await ui.shot('b91-gmail-card-light')
  await host(ui, ['app', 'appearance', 'resolved'], 'dark')
  await expect(card).toHaveAttribute('data-appearance', 'dark')
  await ui.shot('b91-gmail-card-dark')
  await host(ui, ['app', 'appearance', 'resolved'], 'light')
})

// The pinned Calendar row's title and "Event at" line have glyph tops 5 and 24 points
// into the 36 tall row at 2x, and its card is 240 x 257, 5 right of the sidebar's edge.
test('A Calendar row with its next event matches the designed row and card', async ({ ui }) => {
  const pinned = ui.frame.locator('nav.clu-sidebar .clu-tab-row[data-tab-id]').first()
  const id = await pinned.getAttribute('data-tab-id')
  if (!id) throw new Error('no pinned row')
  await host(ui, ['tabs', id, 'url'], 'https://calendar.google.com/calendar/u/0/r/week/2026/11/11')
  await host(ui, ['tabs', id, 'title'], 'Example.com - Calendar - Week of November 9, 2026')
  await host(ui, ['tabs', id, 'subtitle'], 'Event at 4:30 PM')
  const stack = pinned.locator('.clu-row-title-stack[data-event]')
  await expect(stack.locator('.clu-row-subtitle')).toHaveText('Event at 4:30 PM')
  await expect(stack.locator('.clu-row-title')).toHaveCSS('transform', 'matrix(1, 0, 0, 1, 0, -8.5)')
  await expect(stack.locator('.clu-row-subtitle')).toHaveCSS('font-size', '11.5px')
  const row = await pinned.boundingBox()
  const title = await stack.locator('.clu-row-title').boundingBox()
  const subtitle = await stack.locator('.clu-row-subtitle').boundingBox()
  if (!row || !title || !subtitle) throw new Error('no boxes')
  expect(Math.round(row.height)).toBe(36)
  // The boxes: a 21 tall title line moved up 8.5, the 16 tall subtitle 1.5 under the middle (glyphs 19 apart).
  expect(subtitle.y - title.y).toBeCloseTo(20.5, 1)
  await pinned.hover()
  const card = ui.page.frameLocator('iframe.passive[data-slot="2"]').locator('.clu-live-card')
  await expect.poll(async () => Math.round((await card.boundingBox())?.height ?? 0)).toBe(257)
  const nav = await ui.frame.locator('nav.clu-sidebar').boundingBox()
  const box = await card.boundingBox()
  if (!nav || !box) throw new Error('no boxes')
  expect(Math.abs(box.x - (nav.x + nav.width) - 5)).toBeLessThanOrEqual(1)
  await ui.shot('b91-calendar-row-and-card')
})
