import { describe, expect, it } from 'vitest'
import { createFakeHost } from '../renderer/common/bridge/fake'
import { FAKE_GROUPS } from '../renderer/common/bridge/fake-groups'
import { FAKE } from '../renderer/common/bridge/fake-seed'
import { containerHost } from './containers'
import { gatherGroups, groupForDrop, groupTabs, nextGroupColor, nextGroupName } from './groups'
import { sidebarOrder } from './tabs'

describe('group rules', () => {
  it('names and colors a new group after the ones there', () => {
    expect(nextGroupName([])).toBe('Group 1')
    expect(nextGroupName(['Group 1', 'Group 3', 'Trip'])).toBe('Group 2')
    expect(nextGroupColor([])).toBe('blue')
    expect(nextGroupColor(['blue', 'red'])).toBe('yellow')
    expect(nextGroupColor(['blue', 'red', 'yellow', 'green', 'pink', 'purple', 'cyan', 'orange'])).toBe('blue')
  })

  it('gathers split-up members at the first one, order kept', () => {
    const rows = ['a1', 'x', 'b1', 'a2', 'y', 'b2']
    expect(gatherGroups(rows, (r) => (r.length > 1 ? (r[0] ?? null) : null))).toEqual(['a1', 'a2', 'x', 'b1', 'b2', 'y'])
  })

  it('joins only strictly inside a group, or where asked', () => {
    const list = [null, 'g', 'g', null]
    expect(groupForDrop(list, 2, null)).toBe('g')
    expect(groupForDrop(list, 1, null)).toBeNull()
    expect(groupForDrop(list, 3, null)).toBeNull()
    expect(groupForDrop(list, 3, 'g')).toBe('g')
  })
})

describe('sidebarOrder with groups', () => {
  it('leaves out the rows of a closed group, except the active tab', () => {
    const host = createFakeHost(undefined, { groups: true })
    const before = sidebarOrder(host.state(), FAKE.window)
    expect(before).toContain(FAKE.tab(21))
    // The seed's Pinned group is closed.
    expect(before).not.toContain(FAKE.tab(10))
    const s = structuredClone(host.state())
    const w = s.windows[FAKE.window]
    if (w) w.activeTabId = FAKE.tab(10)
    expect(sidebarOrder(s, FAKE.window)).toContain(FAKE.tab(10))
    expect(sidebarOrder(s, FAKE.window)).not.toContain(FAKE.tab(11))
  })
})

describe('FakeBridge groups', () => {
  const setup = () => {
    const host = createFakeHost(undefined, { groups: true })
    return { host, ui: host.connect({ surface: 'ui' }), today: () => host.state().spaces[FAKE.spaces.home]?.today ?? [] }
  }

  it('makes a group from a selection, and drops it with its last tab', async () => {
    const { host, ui, today } = setup()
    const r = await ui.groups.create({ tabIds: [FAKE.tab(24), FAKE.tab(20)] })
    if (!r.ok) throw new Error('no group')
    const id = r.value.groupId
    expect(host.state().groups[id]).toMatchObject({ name: 'Group 1', color: 'blue' })
    expect(groupTabs(host.state(), id)).toEqual([FAKE.tab(24), FAKE.tab(20)])
    const at = today().indexOf(FAKE.tab(24))
    expect(today()[at + 1]).toBe(FAKE.tab(20))
    await ui.tabs.close({ tabId: FAKE.tab(24) })
    await ui.tabs.close({ tabId: FAKE.tab(20) })
    expect(host.state().groups[id]).toBeUndefined()
  })

  it('keeps a group in one piece when a tab moves in, out or away', async () => {
    const { host, ui, today } = setup()
    const { trip } = FAKE_GROUPS
    const at = today().indexOf(FAKE.tab(21))
    await ui.tabs.move({ nodeId: FAKE.tab(20), target: { section: 'today', spaceId: FAKE.spaces.home, index: at } })
    // It was the first row, so after it left, index `at` is between the group's two rows.
    expect(groupTabs(host.state(), trip)).toEqual([FAKE.tab(21), FAKE.tab(20), FAKE.tab(22)])
    await ui.groups.removeTabs({ tabIds: [FAKE.tab(21)] })
    expect(groupTabs(host.state(), trip)).toEqual([FAKE.tab(20), FAKE.tab(22)])
    expect(host.state().tabs[FAKE.tab(21)]?.groupId).toBeNull()
    await ui.tabs.move({ nodeId: FAKE.tab(22), target: { section: 'favorite', index: 0 } })
    expect(host.state().tabs[FAKE.tab(22)]?.groupId).toBeNull()
    expect(groupTabs(host.state(), trip)).toEqual([FAKE.tab(20)])
  })

  it('moves a whole group to Pinned of another space', async () => {
    const { host, ui } = setup()
    const { trip } = FAKE_GROUPS
    expect((await ui.groups.move({ groupId: trip, target: { section: 'pinned', spaceId: FAKE.spaces.work, parentId: null, index: 0 } })).ok).toBe(true)
    expect(host.state().groups[trip]?.spaceId).toBe(FAKE.spaces.work)
    expect(groupTabs(host.state(), trip)).toEqual([FAKE.tab(21), FAKE.tab(22)])
    expect(host.state().tabs[FAKE.tab(21)]).toMatchObject({ section: 'pinned', spaceId: FAKE.spaces.work })
    expect(await ui.groups.move({ groupId: trip, target: { section: 'favorite', index: 0 } })).toMatchObject({ ok: false })
  })
})

describe('containerHost', () => {
  it('reads a host from a URL or a bare name and refuses junk', () => {
    expect(containerHost(' https://www.Bank.example/login?x=1 ')).toBe('bank.example')
    expect(containerHost('mail.example.com')).toBe('mail.example.com')
    expect(containerHost('localhost')).toBe('localhost')
    for (const junk of ['', 'bank', 'a b.com', 'me@bank.example', 'chrome://settings', 'javascript:alert(1)', 'http://[::1]/', `${'a'.repeat(300)}.com`]) expect(containerHost(junk)).toBeNull()
  })
})
