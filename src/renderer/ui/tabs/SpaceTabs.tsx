// Space tab list: the Pinned tree with folders (the space header collapses it), then the Today divider
// with Clear, a New Tab row and Today, right-click row menu, rows sharing a splitId grouped, and the pointer drag of
// rows and folders: the divider and the New Tab row are drop zones, an empty or collapsed Pinned shows a dashed
// zone while dragging.
// The empty area below the rows is no-drag: a right-click opens the empty-area menu and a double-click does nothing
//; a private window's + beside the divider opens the + menu. Scrolling hides the hover card.
// A tab group's rows sit under its header, one level in; a collapsed one shows only the active tab.
// The window's multi-selection drops rows that leave the sidebar order, and Esc clears it.
import { memo, useContext, useEffect, useLayoutEffect, useMemo, useRef, type PointerEvent as ReactPointerEvent, type ReactNode } from 'react'
import type { NodeRef, TabState } from '../../../shared/state'
import { FOLDER_LOADED_TABS_KEY, folderTabs, isLoaded } from '../../../shared/tabs'
import { IconButton } from '../../common/IconButton'
import { PlusIcon } from '../../common/icons'
import { TreeRow } from '../../common/TreeRow'
import { sameItems, StateLensContext, useCluState, useWindowId } from '../../common/useCluState'
import { SplitSidebarRow } from '../split/SplitSidebarRow'
import { FolderRow } from './FolderRow'
import { GroupRow } from './GroupRow'
import { hoverLeave } from './hoverCard'
import { openMenuAt, openSpaceMenu, RENAME_SPACE_EVENT } from './renaming'
import { useSidebarRequest } from './sidebarRequest'
import { actingTabs, dispatchSelection, selectableOrder } from './selection'
import { TabRow } from './TabRow'
import { TidyButton } from './TidyButton'
import { pressRow, useDrag, useDropFlip } from './useSidebarDrag'
import { useRowFlip } from './useRowFlip'
import { clu } from '../../common/clu'

/** Where a row sits in its open tab group, for the group's bar. */
interface InGroup { place: 'mid' | 'last'; color: string }

// Each row reads its own tab, so a title, favicon or loading patch re-renders that row only, not the list.
const DraggableTabRow = memo(function DraggableTabRow({ id, active, dragEnabled, level, inGroup }: { id: string; active: boolean; dragEnabled: boolean; level: number; inGroup?: InGroup }) {
  const tab = useCluState((s) => s.tabs[id])
  const drag = useMemo(() => ({ onPointerDown: (e: ReactPointerEvent<HTMLElement>) => dragEnabled && pressRow(e, id, actingTabs(id)) }), [id, dragEnabled])
  return tab ? <TabRow tab={tab} active={active} level={level} drag={drag} {...(inGroup ? { inGroup: inGroup.place, groupColor: inGroup.color } : {})} /> : null
})

/** A split's row over its members' current tabs. */
function SplitRow({ ids, activeTabId, level, inGroup }: { ids: string[]; activeTabId: string | null; level: number; inGroup?: InGroup }) {
  const members = useCluState((s) => ids.map((x) => s.tabs[x]).filter((t): t is TabState => !!t), sameItems)
  return <SplitSidebarRow tabs={members} activeTabId={activeTabId} level={level} {...(inGroup ? { inGroup: inGroup.place, groupColor: inGroup.color } : {})} />
}

/** Keyed by space: useCluState caches a selector's value per state object, so a list whose spaceId prop changes
 * without a new state object would keep the previous space's rows. */
/** The header's border shows only while rows scroll under it, and the bottom bar's while rows run on under it. */
function markEdges(list: HTMLElement): void {
  const sidebar = list.closest('.clu-sidebar')
  sidebar?.toggleAttribute('data-scrolled', list.scrollTop > 0)
  sidebar?.toggleAttribute('data-rows-below', list.scrollTop + list.clientHeight < list.scrollHeight - 1)
}

export function SpaceTabs({ spaceId, dragEnabled = true, answersAsks = false, floating = false }: { spaceId: string; dragEnabled?: boolean; answersAsks?: boolean; floating?: boolean }) {
  return <SpaceTabList key={spaceId} spaceId={spaceId} dragEnabled={dragEnabled} answersAsks={answersAsks} floating={floating} />
}

function SpaceTabList({ spaceId, dragEnabled, answersAsks, floating }: { spaceId: string; dragEnabled: boolean; answersAsks: boolean; floating: boolean }) {
  const windowId = useWindowId() ?? ''
  const pinned = useCluState((s) => s.spaces[spaceId]?.pinned ?? NO_REFS)
  const pinnedCollapsed = useCluState((s) => s.spaces[spaceId]?.pinnedCollapsed ?? false)
  // While the command bar opens a new tab, New Tab takes the selected row style.
  const composing = useCluState((s) => s.windows[windowId]?.command?.mode === 'new-tab')
  const today = useCluState((s) => s.spaces[spaceId]?.today ?? [], sameItems)
  const folders = useCluState((s) => s.folders)
  const groups = useCluState((s) => s.groups)
  const tabs = useCluState((s) => rowShapes(s.tabs), sameShapes)
  const activeTabId = useCluState((s) => s.windows[windowId]?.activeTabId ?? null)
  // Settings ▸ Advanced ▸ Sidebar: closed folders list their loaded tabs. Read only while it is on, so a tab that loads
  // renders the list only then.
  const loaded = useCluState((s) => (s.settings.global[FOLDER_LOADED_TABS_KEY] === true ? Object.keys(s.tabs).filter((id) => isLoaded(s.tabs[id])) : NO_TABS), sameItems)
  const isPrivate = useCluState((s) => s.windows[windowId]?.private ?? false)
  // Clear archives rows; a Blank Window has none to archive.
  const isBlank = useCluState((s) => s.windows[windowId]?.blank ?? false)
  const dragging = useDrag((v) => v.dragging)
  // A swipe's preview of another profile's space (StateLensContext) only draws: the window's asks and its selection
  // belong to the real list.
  const preview = useContext(StateLensContext) !== null
  useSidebarRequest(windowId, answersAsks && !preview, floating)
  useDropFlip()
  // After the drop FLIP, so a dropped row keeps its slide from the ghost.
  const listRef = useRef<HTMLDivElement>(null)
  const folderShape = useCluState((s) => folderStates({ ...s.folders, ...s.groups }), sameEntries)
  useRowFlip(listRef, { folders: folderShape, pinnedCollapsed })
  // Set from Clear's click until the state push that removes the rows; holds the fallback timer once the reply is in.
  const clearing = useRef<{ hold: ReturnType<typeof setTimeout> | null } | null>(null)
  const endClear = () => {
    listRef.current?.querySelector('.clu-tab-tree')?.removeAttribute('data-clearing')
    if (clearing.current?.hold) clearTimeout(clearing.current.hold)
    clearing.current = null
  }
  // After useRowFlip, which skips the faded rows' copies while the list is clearing.
  useLayoutEffect(() => {
    if (clearing.current) endClear()
  }, [today])
  // Marks whether rows run on under the bottom bar; it follows the list's size as well as its scroll. The bar draws no
  // border line over them.
  useEffect(() => {
    const list = listRef.current
    if (!list || typeof ResizeObserver === 'undefined') return
    const watch = new ResizeObserver(() => markEdges(list))
    watch.observe(list)
    if (list.firstElementChild) watch.observe(list.firstElementChild)
    return () => watch.disconnect()
  }, [])
  const order = useCluState((s) => selectableOrder(s, windowId), sameItems)
  useEffect(() => {
    if (!preview) dispatchSelection({ type: 'prune', order })
  }, [order, preview])
  useEffect(() => {
    const onKey = (e: KeyboardEvent) => {
      if (e.key === 'Escape' && !e.defaultPrevented) dispatchSelection({ type: 'clear' })
    }
    window.addEventListener('keydown', onKey)
    return () => window.removeEventListener('keydown', onKey)
  }, [])

  const renderRows = (ids: string[], level: number, color?: string) => {
    const out: ReactNode[] = []
    const seenSplits = new Set<string>()
    ids.forEach((id, i) => {
      const tab = tabs[id]
      if (!tab) return
      const splitId = tab.splitId
      if (splitId && seenSplits.has(splitId)) return
      const members = splitId ? ids.filter((x) => tabs[x]?.splitId === splitId) : [id]
      const inGroup: InGroup | undefined = color ? { place: i + members.length >= ids.length ? 'last' : 'mid', color } : undefined
      if (splitId) {
        seenSplits.add(splitId)
        out.push(<SplitRow key={splitId} ids={members} activeTabId={activeTabId} level={level} {...(inGroup ? { inGroup } : {})} />)
      } else out.push(<DraggableTabRow key={id} id={id} active={id === activeTabId} dragEnabled={dragEnabled} level={level} {...(inGroup ? { inGroup } : {})} />)
    })
    return out
  }

  /** Rows of one list, each group's under its header. */
  const renderList = (ids: string[], level = 1) => {
    const out: ReactNode[] = []
    const seen = new Set<string>()
    const groupOf = (id: string) => groups[tabs[id]?.groupId ?? '']
    let run: string[] = []
    const flush = () => {
      if (run.length) out.push(...renderRows(run, level))
      run = []
    }
    for (const id of ids) {
      const group = groupOf(id)
      if (!group) {
        run.push(id)
        continue
      }
      if (seen.has(group.id)) continue
      seen.add(group.id)
      flush()
      const members = ids.filter((x) => tabs[x]?.groupId === group.id)
      const shown = !group.collapsed ? members : activeTabId && members.includes(activeTabId) ? activeRun(activeTabId) : []
      out.push(<GroupRow key={group.id} group={group} level={level} dragEnabled={dragEnabled} />)
      out.push(...renderRows(shown, level + 1, group.color))
    }
    flush()
    return out
  }

  /** The active tab, or its whole split (a split's members sit together in one list), for a collapsed folder. */
  const activeRun = (id: string): string[] => {
    const splitId = tabs[id]?.splitId
    return splitId ? Object.keys(tabs).filter((x) => tabs[x]?.splitId === splitId) : [id]
  }

  /** A collapsed folder (or Pinned section) still shows the window's active tab beneath it. */
  const holdsActive = (refs: readonly NodeRef[], seen: Set<string>): boolean =>
    refs.some((r) => (r.kind === 'tab' ? r.id === activeTabId : !seen.has(r.id) && (seen.add(r.id), holdsActive(folders[r.id]?.children ?? [], seen))))

  /** What a closed folder still shows: the active tab with its split, and its loaded tabs when the setting is on. */
  const closedRows = (folderId: string): string[] => {
    const inside = folderTabs(folders, folderId)
    const shown = new Set(loaded)
    if (activeTabId && inside.includes(activeTabId)) for (const id of activeRun(activeTabId)) shown.add(id)
    return inside.filter((id) => shown.has(id))
  }

  const renderTree = (refs: readonly NodeRef[], level: number, seen: Set<string>): ReactNode[] => {
    const out: ReactNode[] = []
    let run: string[] = []
    const flush = () => {
      if (run.length) out.push(...renderList(run, level))
      run = []
    }
    for (const r of refs) {
      if (r.kind === 'tab') {
        run.push(r.id)
        continue
      }
      flush()
      const folder = folders[r.id]
      if (!folder || seen.has(r.id)) continue
      seen.add(r.id)
      out.push(<FolderRow key={r.id} folder={folder} level={level} dragEnabled={dragEnabled} />)
      if (!folder.collapsed) out.push(...renderTree(folder.children, level + 1, seen))
      else out.push(...renderRows(closedRows(r.id), level + 1))
    }
    flush()
    return out
  }

  const showPinned = pinnedCollapsed ? (activeTabId && holdsActive(pinned, new Set()) ? renderRows(activeRun(activeTabId), 1) : []) : renderTree(pinned, 1, new Set())

  const newTab = () => void clu().command.open({ mode: 'new-tab' })
  // Clear starts at once. In the click's first frame the titles go, the favicons and the
  // divider fade over about 50 ms (tabs.css, useRowFlip.ts) and New Tab slides up as soon as the push removes the rows.
  // The rows stay hidden until that push (endClear runs in its render's layout effect), so they never show again for a
  // frame between the reply and the push.
  const clearToday = () => {
    const tree = listRef.current?.querySelector('.clu-tab-tree')
    tree?.setAttribute('data-clearing', '')
    const run = { hold: null as ReturnType<typeof setTimeout> | null }
    clearing.current = run
    clu()
      .archive.clearToday({ spaceId })
      .then(
        () => {
          if (clearing.current === run) run.hold = setTimeout(endClear, CLEAR_HOLD_MS)
        },
        () => {
          if (clearing.current === run) endClear()
        }
      )
  }
  return (
    <div
      ref={listRef}
      className="clu-tab-list"
      onScroll={(e) => {
        hoverLeave()
        markEdges(e.currentTarget)
      }}
      onContextMenu={(e) => {
        if (e.target !== e.currentTarget) return
        e.preventDefault()
        // Empty sidebar space opens the space's menu at the pointer.
        void openSpaceMenu(spaceId, { x: Math.round(e.clientX), y: Math.round(e.clientY) }, () => window.dispatchEvent(new CustomEvent(RENAME_SPACE_EVENT, { detail: spaceId })))
      }}
    >
      <div className="clu-tab-tree" role="tree" aria-label="Tabs">
        {/* Neither section has a label: the pinned rows sit right under the space header (which collapses
            them) and a divider with Clear sets Today apart. While dragging, an empty or collapsed Pinned gets a zero-height
            drop marker, so nothing moves. */}
        {dragging && (!pinned.length || pinnedCollapsed) ? <div className="clu-drop-marker" data-drop-zone="pinned" aria-hidden="true" /> : null}
        {showPinned}
        <div className="clu-today-divider" data-section="today" data-drop-zone="today" data-clearable={today.length > 0} />
        <TreeRow selected={false} className="clu-new-tab" data-new-tab="true" data-active={composing || undefined} data-drop-zone="today" onClick={newTab} onKeyDown={(e) => e.key === 'Enter' && newTab()}>
          <PlusIcon />
          <span className="clu-row-title">New Tab</span>
        </TreeRow>
        {renderList(today)}
      </div>
      {/* Outside the tree (a tree owns only tree items), anchored to the Today divider in CSS: Clear shows while the
          pointer is over the sidebar. A normal window's + is the space switcher's in the footer; a private window has no
          switcher, so its + sits here. */}
      {today.length && !isBlank ? (
        <button type="button" className="clu-today-clear" data-clear-today="true" onClick={clearToday}>
          {/* A down arrow before the label (12 x 9 box at w - 58.5). */}
          <svg width="9" height="9" viewBox="0 0 9 9" fill="none" stroke="currentColor" strokeWidth="1.4" strokeLinecap="round" strokeLinejoin="round" aria-hidden="true">
            <path d="M4.5 1v7M1.5 5l3 3 3-3" />
          </svg>
          Clear
        </button>
      ) : null}
      {isBlank ? null : <TidyButton spaceId={spaceId} count={today.length} />}
      {isPrivate ? (
        <IconButton
          aria-label="New"
          className="clu-section-new"
          data-new-menu="true"
          onClick={(e) => {
            const r = e.currentTarget.getBoundingClientRect()
            void openMenuAt('new', { x: r.x, y: r.y, width: r.width, height: r.height })
          }}
        >
          <PlusIcon />
        </IconButton>
      ) : null}
    </div>
  )
}

const NO_REFS: NodeRef[] = []
const NO_TABS: string[] = []
/** How long faded rows wait for the state push after the reply before they show again (nothing was cleared). */
const CLEAR_HOLD_MS = 1000

/** What the list needs of a tab: its split and its group, plus every field that changes a row's height. useRowFlip slides rows after
 * the list renders, so the list must render whenever a row's place can move, and only then. */
interface RowShape {
  splitId: string | null
  groupId: string | null
  key: string
}

export function rowShapes(tabs: Readonly<Record<string, TabState>>): Record<string, RowShape> {
  const out: Record<string, RowShape> = {}
  for (const [id, t] of Object.entries(tabs)) {
    out[id] = { splitId: t.splitId, groupId: t.groupId ?? null, key: `${t.splitId ?? ''}\u0000${t.groupId ?? ''}\u0000${t.section}\u0000${t.offPinned}\u0000${t.subtitle !== null && t.subtitle !== ''}\u0000${t.titleOverride ?? ''}` }
  }
  return out
}

export function sameShapes(a: Record<string, RowShape>, b: Record<string, RowShape>): boolean {
  const ka = Object.keys(a)
  return ka.length === Object.keys(b).length && ka.every((k) => a[k]?.key === b[k]?.key)
}

/** Folder id to collapsed, for the row motion's timing. */
function folderStates(folders: Readonly<Record<string, { collapsed: boolean }>>): Record<string, boolean> {
  const out: Record<string, boolean> = {}
  for (const [id, f] of Object.entries(folders)) out[id] = f.collapsed
  return out
}

function sameEntries(a: Record<string, boolean>, b: Record<string, boolean>): boolean {
  const ka = Object.keys(a)
  return ka.length === Object.keys(b).length && ka.every((k) => a[k] === b[k])
}
