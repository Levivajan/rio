// Tab groups: a group is a mark on neighbouring rows of one list, as in Chromium's tab
// strip. CluTabTree keeps the members together (clu_tab_tree_groups.cc); the pure parts the UI and the FakeBridge need
// are here.
import type { CluState } from './state'

/** Chromium's nine group colors in its own order (tab_groups::TabGroupColorId), so an extension's color is one of ours. */
export const GROUP_COLORS = ['grey', 'blue', 'red', 'yellow', 'green', 'pink', 'purple', 'cyan', 'orange'] as const
export type GroupColor = (typeof GROUP_COLORS)[number]
export const MAX_GROUP_NAME = 200

export const isGroupColor = (v: unknown): v is GroupColor => (GROUP_COLORS as readonly unknown[]).includes(v)

/** "Group N" with the lowest N no group of the space has, as NextGroupName() in clu_tab_tree_groups.cc. */
export function nextGroupName(taken: Iterable<string>, stem = 'Group'): string {
  const names = new Set(taken)
  let n = 1
  while (names.has(`${stem} ${n}`)) n++
  return `${stem} ${n}`
}

/** The first color no group of the space uses (grey last), else blue: NextGroupColor() in clu_tab_tree_groups.cc. */
export function nextGroupColor(used: Iterable<string>): GroupColor {
  const taken = new Set(used)
  return GROUP_COLORS.find((c) => c !== 'grey' && !taken.has(c)) ?? 'blue'
}

/** Brings the members of each group together at its first member, order kept (GatherGroups() in C++). */
export function gatherGroups<T>(rows: readonly T[], groupOf: (row: T) => string | null): T[] {
  const out: T[] = []
  const done = new Set<string>()
  for (const row of rows) {
    const g = groupOf(row)
    if (g === null) out.push(row)
    else if (!done.has(g)) {
      done.add(g)
      out.push(...rows.filter((r) => groupOf(r) === g))
    }
  }
  return out
}

/** The group a row landing at `index` of `list` joins: the one it falls strictly inside, else the one asked for
 *  (GroupForDrop() in C++). `list` is without the moved rows. */
export function groupForDrop(list: readonly (string | null)[], index: number, asked: string | null): string | null {
  const before = list[index - 1] ?? null
  if (before !== null && before === (list[index] ?? null)) return before
  return asked
}

/** A group's rows in list order. */
export function groupTabs(state: Pick<CluState, 'tabs' | 'spaces' | 'folders' | 'groups'>, groupId: string): string[] {
  const group = state.groups[groupId]
  const space = group ? state.spaces[group.spaceId] : undefined
  if (!space) return []
  const has = (id: string) => state.tabs[id]?.groupId === groupId
  const today = space.today.filter(has)
  if (today.length) return today
  const lists = [space.pinned, ...Object.values(state.folders).filter((f) => f.spaceId === space.id).map((f) => f.children)]
  for (const list of lists) {
    const ids = list.filter((r) => r.kind === 'tab' && has(r.id)).map((r) => r.id)
    if (ids.length) return ids
  }
  return []
}
