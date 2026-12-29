// FakeBridge handlers and seed for tab groups and containers, answered as
// CluGroupsHandler and CluContainersHandler do. Containers only change the row's mark here: the harness has no pages.
// The seed is opt-in (`?groups=1` in the harness), so other specs keep the plain sidebar.
import { containerHost, MAX_CONTAINERS, type ContainerState } from '../../../shared/containers'
import { gatherGroups, GROUP_COLORS, groupTabs, nextGroupColor, nextGroupName, type GroupColor } from '../../../shared/groups'
import type { CluState, NodeRef, TabGroupState } from '../../../shared/state'
import type { DropTarget } from '../../../shared/tabs'
import type { MenuItem } from '../../../shared/types'
import { FAKE } from './fake-seed'

const uuid = () => crypto.randomUUID()

export const FAKE_GROUPS = {
  trip: '00000000-0000-4000-8000-000600000001',
  spec: '00000000-0000-4000-8000-000600000002',
  containers: { work: '00000000-0000-4000-8000-000700000001', bank: '00000000-0000-4000-8000-000700000002' }
} as const

/** The seed with an open group in Today, a closed one in Pinned, and two containers in use. */
export function withGroupsSeed(state: CluState): CluState {
  const { trip, spec, containers } = FAKE_GROUPS
  const mark = (n: number, fields: Partial<CluState['tabs'][string]>) => ({ [FAKE.tab(n)]: { ...(state.tabs[FAKE.tab(n)] as CluState['tabs'][string]), ...fields } })
  return {
    ...state,
    tabs: {
      ...state.tabs,
      ...mark(21, { groupId: trip }),
      ...mark(22, { groupId: trip, containerId: containers.work }),
      ...mark(24, { containerId: containers.bank }),
      ...mark(3, { containerId: containers.work }),
      ...mark(10, { groupId: spec }),
      ...mark(11, { groupId: spec })
    },
    groups: {
      [trip]: { id: trip, spaceId: FAKE.spaces.home, name: 'Conference trip', color: 'purple', collapsed: false },
      [spec]: { id: spec, spaceId: FAKE.spaces.home, name: 'Sidebar spec', color: 'green', collapsed: true }
    },
    containers: { [FAKE.profile]: [{ id: containers.work, name: 'Work', color: 'orange' }, { id: containers.bank, name: 'Banking', color: 'green' }] },
    containerSites: { [FAKE.profile]: [{ host: 'shop.example.com', containerId: containers.bank }] }
  }
}

export interface GroupsHost {
  state(): CluState
  set(path: string[], value: unknown): void
  del(path: string[]): void
  profileOf(windowId: string): string
  deleteRow(windowId: string, tabId: string): void
  fail(code: 'not-found' | 'rejected', reason?: string): unknown
}

export function fakeGroups(host: GroupsHost) {
  const { state, set, del } = host
  const list = (target: { section: 'pinned' | 'today'; spaceId: string; parentId?: string | null }): NodeRef[] =>
    target.section === 'today'
      ? (state().spaces[target.spaceId]?.today ?? []).map((id) => ({ kind: 'tab' as const, id }))
      : ((target.parentId ? state().folders[target.parentId]?.children : state().spaces[target.spaceId]?.pinned) ?? [])
  const put = (target: { section: 'pinned' | 'today'; spaceId: string; parentId?: string | null }, refs: readonly NodeRef[]) => {
    if (target.section === 'today') set(['spaces', target.spaceId, 'today'], refs.map((r) => r.id))
    else if (target.parentId) set(['folders', target.parentId, 'children'], refs)
    else set(['spaces', target.spaceId, 'pinned'], refs)
  }
  const placeOf = (tabId: string) => {
    const t = state().tabs[tabId]
    return t && t.section !== 'favorite' && t.spaceId ? { section: t.section, spaceId: t.spaceId, parentId: t.parentId } : null
  }
  /** After every change: rows of a group sit together, and a group without rows goes. */
  const tidy = (spaceId: string) => {
    const lists = [
      { section: 'today' as const, spaceId },
      { section: 'pinned' as const, spaceId, parentId: null },
      ...Object.values(state().folders).filter((f) => f.spaceId === spaceId).map((f) => ({ section: 'pinned' as const, spaceId, parentId: f.id }))
    ]
    for (const l of lists) {
      const refs = list(l)
      const next = gatherGroups(refs, (r) => (r.kind === 'tab' ? (state().tabs[r.id]?.groupId ?? null) : null))
      if (next.some((r, i) => r.id !== refs[i]?.id)) put(l, next)
    }
    for (const g of Object.values(state().groups)) if (groupTabs(state(), g.id).length === 0) del(['groups', g.id])
  }
  /** A split goes in and out of a group whole. */
  const withSplits = (ids: readonly string[]) => {
    const out: string[] = []
    for (const id of ids) {
      const split = state().tabs[id]?.splitId
      const more = split ? Object.values(state().tabs).filter((t) => t.splitId === split).map((t) => t.id) : [id]
      for (const x of more) if (!out.includes(x)) out.push(x)
    }
    return out
  }
  /** Takes the rows out of their lists and puts them together at `index` of the target list (counted without them). */
  const land = (ids: readonly string[], target: { section: 'pinned' | 'today'; spaceId: string; parentId?: string | null }, index: number, groupId: string | null) => {
    for (const id of ids) {
      const from = placeOf(id)
      if (from) put(from, list(from).filter((r) => r.id !== id))
      const t = state().tabs[id]
      if (!t) continue
      set(['tabs', id], { ...t, section: target.section, spaceId: target.spaceId, parentId: target.section === 'pinned' ? (target.parentId ?? null) : null, pinnedUrl: target.section === 'pinned' ? (t.pinnedUrl ?? t.url) : null, groupId })
    }
    const refs = list(target)
    put(target, [...refs.slice(0, index), ...ids.map((id) => ({ kind: 'tab' as const, id })), ...refs.slice(index)])
  }

  function create(tabIds: readonly string[], name?: string, color?: GroupColor): string | null {
    const picks = withSplits(tabIds).filter((id) => placeOf(id))
    const anchor = picks.find((id) => state().tabs[id]?.section === 'today') ?? picks[0]
    const place = anchor ? placeOf(anchor) : null
    if (!anchor || !place) return null
    const ids = picks.filter((id) => state().tabs[id]?.spaceId === place.spaceId)
    const mine = Object.values(state().groups).filter((g) => g.spaceId === place.spaceId)
    const refs = list(place)
    // Inside another group the new one lands before it, so that group stays in one piece.
    const around = state().tabs[anchor]?.groupId
    const first = around && !groupTabs(state(), around).every((id) => ids.includes(id)) ? refs.findIndex((r) => state().tabs[r.id]?.groupId === around) : refs.findIndex((r) => r.id === anchor)
    const index = refs.slice(0, first).filter((r) => !ids.includes(r.id)).length
    const group: TabGroupState = { id: uuid(), spaceId: place.spaceId, name: name?.trim() || nextGroupName(mine.map((g) => g.name)), color: color ?? nextGroupColor(mine.map((g) => g.color)), collapsed: false }
    set(['groups', group.id], group)
    land(ids, place, index, group.id)
    tidy(place.spaceId)
    return group.id
  }
  function add(groupId: string, tabIds: readonly string[]): boolean {
    const group = state().groups[groupId]
    const last = groupTabs(state(), groupId).at(-1)
    const place = last ? placeOf(last) : null
    if (!group || !last || !place) return false
    const ids = withSplits(tabIds).filter((id) => placeOf(id)?.spaceId === group.spaceId && state().tabs[id]?.groupId !== groupId)
    const refs = list(place).filter((r) => !ids.includes(r.id))
    land(ids, place, refs.findIndex((r) => r.id === last) + 1, groupId)
    tidy(group.spaceId)
    return true
  }
  function removeTabs(tabIds: readonly string[]): void {
    for (const groupId of new Set(tabIds.map((id) => state().tabs[id]?.groupId).filter((g): g is string => !!g))) {
      const members = groupTabs(state(), groupId)
      const place = placeOf(members[0] ?? '')
      if (!place) continue
      const ids = withSplits(tabIds).filter((id) => members.includes(id))
      const rest = members.filter((id) => !ids.includes(id))
      const refs = list(place).filter((r) => !ids.includes(r.id))
      const at = rest.length ? refs.findIndex((r) => r.id === rest.at(-1)) + 1 : list(place).findIndex((r) => r.id === members[0])
      land(ids, place, at, null)
      tidy(place.spaceId)
    }
  }
  function move(groupId: string, target: DropTarget): boolean {
    const ids = groupTabs(state(), groupId)
    const group = state().groups[groupId]
    if (!group || !ids.length || target.section === 'favorite' || !state().spaces[target.spaceId]) return false
    const rest = list(target).filter((r) => !ids.includes(r.id))
    // Never inside another group: it goes after that one.
    let index = Math.min(target.index, rest.length)
    const groupAt = (i: number) => state().tabs[rest[i]?.id ?? '']?.groupId ?? null
    while (index > 0 && index < rest.length && groupAt(index) !== null && groupAt(index) === groupAt(index - 1)) index++
    const from = group.spaceId
    set(['groups', groupId, 'spaceId'], target.spaceId)
    land(ids, target, index, groupId)
    tidy(from)
    tidy(target.spaceId)
    return true
  }
  const ungroup = (groupId: string) => {
    for (const id of groupTabs(state(), groupId)) set(['tabs', id, 'groupId'], null)
    del(['groups', groupId])
  }
  const close = (windowId: string, groupId: string) => {
    for (const id of groupTabs(state(), groupId)) host.deleteRow(windowId, id)
    del(['groups', groupId])
  }

  // ---- containers ----
  const containers = (profileId: string): ContainerState[] => state().containers[profileId] ?? []
  const known = (profileId: string, id: string | null) => id === null || containers(profileId).some((c) => c.id === id)
  const setTabs = (tabIds: readonly string[], containerId: string | null) => {
    for (const id of tabIds) if (state().tabs[id]) set(['tabs', id, 'containerId'], containerId)
  }
  function createContainer(profileId: string, name: string, color?: GroupColor): string | null {
    const all = containers(profileId)
    const clean = name.trim()
    if (!clean || all.length >= MAX_CONTAINERS) return null
    const id = uuid()
    set(['containers', profileId], [...all, { id, name: clean, color: color ?? nextGroupColor(all.map((c) => c.color)) }])
    return id
  }
  function setSite(profileId: string, site: string, containerId: string | null): boolean {
    const h = containerHost(site)
    if (!h || !known(profileId, containerId)) return false
    const rest = (state().containerSites[profileId] ?? []).filter((r) => r.host !== h)
    set(['containerSites', profileId], containerId ? [...rest, { host: h, containerId }] : rest)
    return true
  }

  const item = (id: string, label: string, enabled = true, checked?: boolean): MenuItem => ({ kind: 'item', id, label, enabled, ...(checked === undefined ? {} : { checked }) })
  const sep: MenuItem = { kind: 'separator' }
  /** The Group and Container submenus of a row's menu (GroupMenuItems and ContainerMenuItems in clu_menu_items.cc). */
  function rowItems(tabId: string): MenuItem[] {
    const tab = state().tabs[tabId]
    if (!tab) return []
    const out: MenuItem[] = []
    if (tab.section !== 'favorite') {
      const mine = Object.values(state().groups).filter((g) => g.spaceId === tab.spaceId)
      out.push({
        kind: 'item', id: 'tabs.group', label: 'Tab Group',
        submenu: [item('tabs.group.new', 'New Group'), ...(mine.length ? [sep, ...mine.map((g) => item(`tabs.group:${g.id}`, g.name, true, g.id === tab.groupId))] : []), ...(tab.groupId ? [sep, item('tabs.group.leave', 'Remove from Group')] : [])]
      })
    }
    const h = containerHost(tab.url)
    const all = containers(tab.profileId)
    const current = all.find((c) => c.id === tab.containerId)
    const rule = (state().containerSites[tab.profileId] ?? []).find((r) => r.host === h)
    out.push({
      kind: 'item', id: 'tabs.container', label: 'Container',
      submenu: [
        item('tabs.container.none', 'None', true, !current),
        ...all.map((c) => item(`tabs.container:${c.id}`, c.name, true, c.id === current?.id)),
        sep,
        ...(h && (current || rule) ? [item('tabs.container.site', `Always Open ${h} in ${(rule && all.find((c) => c.id === rule.containerId)?.name) ?? current?.name ?? ''}`, true, !!rule)] : []),
        item('tabs.container.new', 'New Container')
      ]
    })
    return out
  }
  /** Default Container ▸ in a space's menu; not there until the profile has one. */
  const spaceItems = (spaceId: string): MenuItem[] => {
    const space = state().spaces[spaceId]
    const all = containers(space?.profileId ?? '')
    if (!all.length) return []
    return [{ kind: 'item', id: 'space.container', label: 'Default Container', submenu: [item('space.container.none', 'None', true, !space?.containerId), ...all.map((c) => item(`space.container:${c.id}`, c.name, true, c.id === space?.containerId))] }]
  }
  /** What a new tab of a space opens in: the site's rule, else the space's default (ContainerForNewTab() in C++). */
  function containerFor(spaceId: string, url: string): string | null {
    const space = state().spaces[spaceId]
    const h = containerHost(url)
    const rules = state().containerSites[space?.profileId ?? ''] ?? []
    const rule = h ? rules.filter((r) => h === r.host || h.endsWith(`.${r.host}`)).sort((a, b) => b.host.length - a.host.length)[0] : undefined
    return rule?.containerId ?? space?.containerId ?? null
  }
  const groupMenu = (groupId: string): MenuItem[] => [
    item('group.rename', 'Rename…'),
    { kind: 'item', id: 'group.color', label: 'Color', submenu: GROUP_COLORS.map((c) => item(`group.color:${c}`, c.charAt(0).toUpperCase() + c.slice(1), true, c === state().groups[groupId]?.color)) },
    sep,
    item('group.newTab', 'New Tab in Group'),
    sep,
    item('group.ungroup', 'Ungroup'),
    item('group.close', 'Close Group')
  ]
  function menuAnswer(windowId: string, props: { tabId?: string; groupId?: string; spaceId?: string }, result: string): void {
    const { tabId, groupId, spaceId } = props
    if (spaceId && result === 'space.container.none') set(['spaces', spaceId, 'containerId'], null)
    else if (spaceId && result.startsWith('space.container:')) set(['spaces', spaceId, 'containerId'], result.slice('space.container:'.length))
    const tab = tabId ? state().tabs[tabId] : undefined
    if (tab && tabId) {
      if (result === 'tabs.group.new') create([tabId])
      else if (result === 'tabs.group.leave') removeTabs([tabId])
      else if (result.startsWith('tabs.group:')) add(result.slice('tabs.group:'.length), [tabId])
      else if (result === 'tabs.container.none') setTabs([tabId], null)
      else if (result.startsWith('tabs.container:')) setTabs([tabId], result.slice('tabs.container:'.length))
      else if (result === 'tabs.container.new') setTabs([tabId], createContainer(tab.profileId, `Container ${containers(tab.profileId).length + 1}`))
      else if (result === 'tabs.container.site') {
        const h = containerHost(tab.url) ?? ''
        const ruled = (state().containerSites[tab.profileId] ?? []).some((r) => r.host === h)
        setSite(tab.profileId, h, ruled ? null : tab.containerId)
      }
    } else if (groupId && state().groups[groupId]) {
      if (result === 'group.ungroup') ungroup(groupId)
      else if (result === 'group.close') close(windowId, groupId)
      else if (result.startsWith('group.color:')) set(['groups', groupId, 'color'], result.slice('group.color:'.length))
    }
  }

  return {
    rowItems,
    groupMenu,
    spaceItems,
    containerFor,
    menuAnswer,
    tidy,
    handlers: {
      'groups.create': (p: { tabIds: string[]; name?: string; color?: GroupColor }) => {
        const groupId = create(p.tabIds, p.name, p.color)
        return groupId ? { groupId } : host.fail('rejected', 'bad-target')
      },
      'groups.update': (p: { groupId: string; name?: string; color?: GroupColor; collapsed?: boolean }) => {
        const g = state().groups[p.groupId]
        if (!g) return host.fail('not-found')
        set(['groups', g.id], { ...g, ...(p.name?.trim() ? { name: p.name.trim() } : {}), ...(p.color ? { color: p.color } : {}), ...(p.collapsed === undefined ? {} : { collapsed: p.collapsed }) })
        return null
      },
      'groups.add': (p: { groupId: string; tabIds: string[] }) => (add(p.groupId, p.tabIds) ? null : host.fail('not-found')),
      'groups.removeTabs': (p: { tabIds: string[] }) => (removeTabs(p.tabIds), null),
      'groups.move': (p: { groupId: string; target: DropTarget }) => (move(p.groupId, p.target) ? null : host.fail('rejected', 'bad-target')),
      'groups.ungroup': (p: { groupId: string }) => (ungroup(p.groupId), null),
      'groups.close': (p: { groupId: string }, { windowId }: { windowId: string }) => (close(windowId, p.groupId), null),
      'containers.create': (p: { profileId?: string; name: string; color?: GroupColor }, { windowId }: { windowId: string }) => {
        const containerId = createContainer(p.profileId ?? host.profileOf(windowId), p.name, p.color)
        return containerId ? { containerId } : host.fail('rejected', 'bad-target')
      },
      'containers.update': (p: { profileId?: string; containerId: string; name?: string; color?: GroupColor }, { windowId }: { windowId: string }) => {
        const profile = p.profileId ?? host.profileOf(windowId)
        set(['containers', profile], containers(profile).map((c) => (c.id === p.containerId ? { ...c, ...(p.name?.trim() ? { name: p.name.trim() } : {}), ...(p.color ? { color: p.color } : {}) } : c)))
        return null
      },
      'containers.remove': (p: { profileId?: string; containerId: string }, { windowId }: { windowId: string }) => {
        const profile = p.profileId ?? host.profileOf(windowId)
        set(['containers', profile], containers(profile).filter((c) => c.id !== p.containerId))
        set(['containerSites', profile], (state().containerSites[profile] ?? []).filter((r) => r.containerId !== p.containerId))
        setTabs(Object.values(state().tabs).filter((t) => t.containerId === p.containerId).map((t) => t.id), null)
        for (const s of Object.values(state().spaces)) if (s.containerId === p.containerId) set(['spaces', s.id, 'containerId'], null)
        return null
      },
      'containers.clearData': () => null,
      'containers.setTabs': (p: { tabIds: string[]; containerId: string | null }, { windowId }: { windowId: string }) => (known(host.profileOf(windowId), p.containerId) ? (setTabs(p.tabIds, p.containerId), null) : host.fail('not-found')),
      'containers.setSite': (p: { profileId?: string; site: string; containerId: string | null }, { windowId }: { windowId: string }) => (setSite(p.profileId ?? host.profileOf(windowId), p.site, p.containerId) ? null : host.fail('rejected', 'bad-target')),
      'containers.setSpaceDefault': (p: { spaceId: string; containerId: string | null }) => {
        const s = state().spaces[p.spaceId]
        if (!s || !known(s.profileId, p.containerId)) return host.fail('not-found')
        set(['spaces', s.id, 'containerId'], p.containerId)
        return null
      }
    }
  }
}
