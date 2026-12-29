// Shortcuts: every command of the key table with its keys in
// a keycap field, a search over names and keys, click a field to record a new shortcut, conflicts named with Replace,
// a reset per changed row and Reset All Shortcuts. Everything saves to the global `shortcuts.custom` setting, which the
// browser applies to the key table, the menus and the Peek, and the WebUIs to their tooltips and the command bar.
// While beta.notchCommandBar is on, the notch's global chord gets a row too; a key a command answers to is refused for
// it (a global hot key would take it from every Rio window), so its conflict note has no Replace.
// Favorites and pinned tabs have rows at the end, for a key of their own:
// the window's profile's, as the state has them, or a picked profile's, read from the browser, plus any row that still
// has a key and is no longer there.
import { Fragment, useCallback, useEffect, useMemo, useRef, useState } from 'react'
import { chordKey, commandTable, formatChord, parseChord, type CommandEntry } from '../../../../shared/commands'
import { chordFromKey, chordOwner, customShortcuts, effectiveTable, isReservedChord, isTabShortcutId, keysOf, SHORTCUTS_KEY, SHORTCUTS_PRIORITY_KEY, tabShortcutId, tabShortcuts, type CustomShortcuts, type KeyLayout } from '../../../../shared/shortcuts'
import type { ProfileTab } from '../../../../shared/ipc/data'
import { clu } from '../../../common/clu'
import { Dialog } from '../../../common/Dialog'
import { Button, Select } from '../../../common/controls'
import { profileOptions } from '../../../settings-sections/data/parts/profile'
import { useSetting } from '../../../settings-sections/data/parts/useSetting'
import { useCluState, useWindowId } from '../../../common/useCluState'
import type { CluState, NodeRef } from '../../../../shared/state'
import { effectiveNotchEntry, NOTCH_COMMAND_BAR_ID, NOTCH_COMMAND_BAR_SWITCH, notchCommandBarEntry } from '../../../../shared/notch'

interface Note { id: string; chord: string; kind: 'reserved' | 'modifier' | 'conflict'; owner?: CommandEntry }

/** The map without `id`'s entry. */
const without = (custom: CustomShortcuts, id: string): CustomShortcuts => Object.fromEntries(Object.entries(custom).filter(([k]) => k !== id))
const same = (a: string, b: string) => chordKey(parseChord(a)) === chordKey(parseChord(b))
/** A row's keys as shipped: the table's, or the notch chord's default. */
const shipped = (id: string) => (id === NOTCH_COMMAND_BAR_ID ? notchCommandBarEntry : commandTable.find((e) => e.id === id))
/** The characters of the user's keyboard layout, or undefined where the engine cannot tell. */
const keyboardLayout = async (): Promise<KeyLayout | undefined> => {
  const { keyboard } = navigator as Navigator & { keyboard?: { getLayoutMap(): Promise<KeyLayout> } }
  try {
    return await keyboard?.getLayoutMap()
  } catch {
    return undefined
  }
}
type TabRows = Pick<CluState, 'favorites' | 'folders' | 'spaceOrder' | 'spaces' | 'tabs'>
interface TabRow { entry: CommandEntry; where: string; kind: 'favorite' | 'pinned' | 'other' }
const hostOf = (url: string): string => {
  try {
    return new URL(url).host
  } catch {
    return ''
  }
}

/** The rows of the tab groups: every favorite, every pinned tab (folders opened, in sidebar order, space by space) and
 *  the other rows with a key: one unpinned since, or one no longer in this profile, so its key can still be removed.
 *  With `other`, the favorites and pinned tabs of a profile the window doesn't show, instead of the window's. */
export function tabRows(s: TabRows, custom: CustomShortcuts, other?: readonly ProfileTab[]): TabRow[] {
  const keys = tabShortcuts(custom)
  const seen = new Set<string>()
  const out: TabRow[] = []
  const add = (rowId: string, kind: TabRow['kind'], where: string, read?: ProfileTab) => {
    const id = tabShortcutId(rowId)
    if (seen.has(id)) return
    seen.add(id)
    const tab = s.tabs[rowId]
    const host = hostOf(read?.url ?? tab?.pinnedUrl ?? tab?.url ?? '')
    const title = read ? read.title || host || 'Untitled' : tab ? tab.titleOverride || tab.title || host || 'Untitled' : 'Unavailable tab'
    const accelerator = keys.get(id)
    out.push({ kind, where: [where, host].filter(Boolean).join(' · '), entry: { id, title, ...(accelerator ? { accelerator } : {}), menu: 'Tabs', variant: 'main', route: 'menu', palette: false } })
  }
  if (other) for (const tab of other) add(tab.id, tab.spaceId ? 'pinned' : 'favorite', tab.spaceId ? (s.spaces[tab.spaceId]?.name ?? '') : '', tab)
  else for (const ids of Object.values(s.favorites)) for (const id of ids) add(id, 'favorite', '')
  const walk = (refs: readonly NodeRef[], where: string, depth = 0) => {
    for (const ref of refs) {
      if (ref.kind === 'tab') add(ref.id, 'pinned', where)
      else if (depth < 16) walk(s.folders[ref.id]?.children ?? [], where, depth + 1)
    }
  }
  if (!other) for (const id of s.spaceOrder) walk(s.spaces[id]?.pinned ?? [], s.spaces[id]?.name ?? '')
  for (const id of Object.keys(custom)) {
    if (!isTabShortcutId(id) || custom[id] === null) continue
    const rowId = id.slice(tabShortcutId('').length)
    add(rowId, 'other', s.tabs[rowId] ? '' : 'Removed, or in another profile')
  }
  return out
}

const display = (e: CommandEntry | undefined) => (e?.accelerator ? formatChord(e.accelerator) : '---')

/** One row per command id (the table lists a few twice for its window kinds), sorted by name. */
export function shortcutRows(table: readonly CommandEntry[] = commandTable): CommandEntry[] {
  const seen = new Set<string>()
  return table.filter((e) => !seen.has(e.id) && seen.add(e.id)).sort((a, b) => a.title.localeCompare(b.title) || a.id.localeCompare(b.id))
}

/** Learn the Essential Shortcuts (Help ▸ Essential Keyboard Shortcuts, `platform.shortcuts`, opens this tab): the keys
 *  to start with, in the user's keys. */
export const ESSENTIAL_SHORTCUTS = ['commandbar.newTab', 'commandbar.editUrl', 'tabs.close', 'archive.reopenClosed', 'tabs.togglePin', 'sidebar.toggle', 'edit.copyUrl', 'split.add', 'spaces.next', 'mini.new'] as const

const MODS = '⌃⌥⇧⌘'
const WORDS: [RegExp, string][] = [
  [/\b(cmd|command)\b/g, '⌘'],
  [/\b(ctrl|control)\b/g, '⌃'],
  [/\b(opt|option|alt)\b/g, '⌥'],
  [/\bshift\b/g, '⇧']
]

/** Whether a row matches the search: its name, an alias, or its keys typed as symbols (⌘W) or words (cmd w, Cmd+W). */
export function matchesQuery(entry: CommandEntry, query: string): boolean {
  const q = query.trim().toLowerCase()
  if (!q) return true
  if (entry.title.toLowerCase().includes(q) || entry.aliases?.some((a) => a.toLowerCase().includes(q))) return true
  let keys = q
  for (const [re, sym] of WORDS) keys = keys.replace(re, sym)
  keys = keys.replace(/[\s+]/g, '')
  // Keys match when the key and the set of modifiers are the same, in any order (⌘⇧W finds ⇧⌘W, ⌘W does not).
  const split = (s: string) => ({ mods: [...s].filter((ch) => MODS.includes(ch)).sort().join(''), key: [...s].filter((ch) => !MODS.includes(ch)).join('') })
  const typed = split(keys)
  if (!typed.mods || !typed.key) return false
  return keysOf(entry).some((k) => {
    const shown = split(formatChord(k).toLowerCase())
    return shown.mods === typed.mods && shown.key === typed.key
  })
}

const PRIORITIES = [
  { value: 'page', label: 'Websites Take Priority' },
  { value: 'browser', label: 'Rio Takes Priority' }
] as const

/** The "…" beside Reset All Shortcuts: whether a page or Rio gets a shortcut first. Esc or a click outside closes it. */
function PriorityMenu({ value, onPick, onClose }: { value: 'page' | 'browser'; onPick: (v: 'page' | 'browser') => void; onClose: () => void }) {
  const ref = useRef<HTMLDivElement>(null)
  useEffect(() => {
    ref.current?.querySelector<HTMLElement>('[aria-checked="true"]')?.focus()
    const away = (e: PointerEvent) => {
      if (!ref.current?.parentElement?.contains(e.target as Node)) onClose()
    }
    window.addEventListener('pointerdown', away, true)
    return () => window.removeEventListener('pointerdown', away, true)
  }, [onClose])
  return (
    <div
      ref={ref}
      role="menu"
      aria-label="Shortcut priority"
      className="clu-sw-sc-menu"
      onKeyDown={(e) => {
        const items = [...(ref.current?.querySelectorAll<HTMLElement>('[role="menuitemradio"]') ?? [])]
        const at = items.indexOf(document.activeElement as HTMLElement)
        if (e.key === 'Escape') onClose()
        else if (e.key === 'ArrowDown' || e.key === 'ArrowUp') items[(at + (e.key === 'ArrowDown' ? 1 : items.length - 1)) % items.length]?.focus()
        else return
        e.preventDefault()
        e.stopPropagation()
      }}
    >
      {PRIORITIES.map((p) => (
        <button key={p.value} type="button" role="menuitemradio" aria-checked={value === p.value} className="clu-sw-sc-menu-item" onClick={() => onPick(p.value)}>
          <span className="clu-sw-sc-menu-check" aria-hidden="true">
            {value === p.value ? '✓' : ''}
          </span>
          {p.label}
        </button>
      ))}
    </div>
  )
}

const NO_TABS: readonly ProfileTab[] = []
const sameJson = (a: unknown, b: unknown) => JSON.stringify(a) === JSON.stringify(b)

/** The favorites and pinned tabs of a profile the window doesn't show; state carries only the window's. */
function useProfileTabs(profileId: string | null): readonly ProfileTab[] {
  const [read, setRead] = useState<{ profileId: string; tabs: readonly ProfileTab[] } | null>(null)
  useEffect(() => {
    if (!profileId) return
    let gone = false
    void clu()
      .settings.readProfileTabs({ profileId })
      .then((r) => {
        if (!gone && r.ok && Array.isArray(r.value?.tabs)) setRead({ profileId, tabs: r.value.tabs })
      })
    return () => {
      gone = true
    }
  }, [profileId])
  return read && read.profileId === profileId ? read.tabs : NO_TABS
}

export function ShortcutsPane() {
  const { value, error, set } = useSetting(SHORTCUTS_KEY, 'global')
  const custom = customShortcuts(value)
  const notchOn = useCluState((s) => s.settings.global[NOTCH_COMMAND_BAR_SWITCH] === true)
  const favorites = useCluState((s) => s.favorites)
  const folders = useCluState((s) => s.folders)
  const spaceOrder = useCluState((s) => s.spaceOrder)
  const spaces = useCluState((s) => s.spaces)
  const tabs = useCluState((s) => s.tabs)
  const windowId = useWindowId()
  const { options: profiles, defaultId: ownProfile } = useCluState(useCallback((s: CluState) => profileOptions(s, windowId), [windowId]), sameJson)
  const [picked, setPicked] = useState<string | null>(null)
  const tabProfile = picked !== null && picked !== ownProfile && profiles.some((p) => p.id === picked) ? picked : null
  const other = useProfileTabs(tabProfile)
  const tabGroup = useMemo(() => tabRows({ favorites, folders, spaceOrder, spaces, tabs }, custom, tabProfile ? other : undefined), [favorites, folders, spaceOrder, spaces, tabs, custom, tabProfile, other])
  const effective = useMemo(
    () => [...effectiveTable(custom), ...(notchOn ? [effectiveNotchEntry(custom)] : []), ...tabGroup.map((t) => t.entry)],
    [custom, notchOn, tabGroup]
  )
  const byId = useMemo(() => new Map(effective.map((e) => [e.id, e])), [effective])
  const rows = useMemo(() => (notchOn ? shortcutRows([...commandTable, notchCommandBarEntry]) : shortcutRows()), [notchOn])
  const [query, setQuery] = useState('')
  const [recording, setRecording] = useState<string | null>(null)
  const [note, setNote] = useState<Note | null>(null)
  const [confirmReset, setConfirmReset] = useState(false)
  const [basics, setBasics] = useState(false)
  const priority = useSetting(SHORTCUTS_PRIORITY_KEY, 'global')
  const [more, setMore] = useState(false)
  const closeMore = useCallback(() => setMore(false), [])

  const write = useCallback((next: CustomShortcuts) => set(next), [set])

  const assign = useCallback(
    (id: string, chord: string, owner?: CommandEntry) => {
      const own = shipped(id)
      // The command's own key again restores it as shipped, alternates included.
      const next = own?.accelerator && same(own.accelerator, chord) ? without(custom, id) : { ...custom, [id]: chord }
      // A key another custom entry holds moves here; a key a command has by default leaves it on its own.
      const theirs = owner ? custom[owner.id] : undefined
      if (owner && typeof theirs === 'string' && same(theirs, chord)) next[owner.id] = null
      // A row has no key of its own to go without.
      write(owner && isTabShortcutId(owner.id) ? without(next, owner.id) : next)
      setNote(null)
    },
    [custom, write]
  )

  const clear = useCallback(
    (id: string) => {
      write(shipped(id)?.accelerator ? { ...custom, [id]: null } : without(custom, id))
    },
    [custom, write]
  )

  const reset = useCallback(
    (id: string) => {
      write(without(custom, id))
      setNote((n) => (n?.id === id ? null : n))
    },
    [custom, write]
  )

  // The user's keyboard layout, read when a field starts recording, so a layout switched since is seen.
  const layout = useRef<KeyLayout | undefined>(undefined)
  useEffect(() => {
    if (recording) void keyboardLayout().then((map) => (layout.current = map))
  }, [recording])

  // While a field records, every key goes to it: Esc cancels, Backspace or Delete clears, a lone Tab moves on.
  useEffect(() => {
    if (!recording) return
    const onKey = (e: KeyboardEvent) => {
      const bare = !e.metaKey && !e.ctrlKey && !e.altKey
      if (bare && e.key === 'Tab') {
        setRecording(null)
        return
      }
      e.preventDefault()
      e.stopPropagation()
      if (bare && !e.shiftKey && e.key === 'Escape') {
        setRecording(null)
        return
      }
      if (bare && !e.shiftKey && (e.key === 'Backspace' || e.key === 'Delete')) {
        setRecording(null)
        setNote(null)
        clear(recording)
        return
      }
      const chord = chordFromKey(e, layout.current)
      if (!chord) return
      setRecording(null)
      if (bare) return setNote({ id: recording, chord, kind: 'modifier' })
      if (isReservedChord(chord)) return setNote({ id: recording, chord, kind: 'reserved' })
      const owner = chordOwner(chord, recording, effective)
      if (owner) return setNote({ id: recording, chord, kind: 'conflict', owner })
      assign(recording, chord)
    }
    window.addEventListener('keydown', onKey, true)
    return () => window.removeEventListener('keydown', onKey, true)
  }, [recording, effective, assign, clear])

  const shown = rows.filter((e) => matchesQuery(byId.get(e.id) ?? e, query))
  const changed = shown.filter((e) => Object.hasOwn(custom, e.id))
  const rest = shown.filter((e) => !Object.hasOwn(custom, e.id))

  const rowsOf = (kind: TabRow['kind']) =>
    tabGroup.filter((t) => t.kind === kind && (matchesQuery(t.entry, query) || t.where.toLowerCase().includes(query.trim().toLowerCase())))
  const tabGroups = ([['favorite', 'Favorites'], ['pinned', 'Pinned Tabs'], ['other', 'Other Tabs']] as const)
    .map(([kind, label]) => ({ label, rows: rowsOf(kind) }))
    .filter((g) => g.rows.length > 0)

  const row = (e: CommandEntry, where?: string) => {
    const tab = isTabShortcutId(e.id)
    const resetLabel = tab ? `Remove the shortcut of ${e.title}` : `Reset ${e.title} to ${display(e)}`
    const now = byId.get(e.id)
    const isRecording = recording === e.id
    const isCustom = Object.hasOwn(custom, e.id)
    const mine = note?.id === e.id ? note : null
    return (
      <li key={e.id} className="clu-sw-sc-row" data-command={e.id} data-custom={isCustom}>
        <span className="clu-sw-sc-title">
          {e.title}
          {where && <span className="clu-sw-sc-where">{where}</span>}
        </span>
        {isCustom && (
          <button type="button" className="clu-sw-sc-reset" aria-label={resetLabel} title={tab ? 'Remove shortcut' : `Reset to ${display(e)}`} onClick={() => reset(e.id)}>
            <svg width="12" height="12" viewBox="0 0 12 12" fill="none" stroke="currentColor" strokeWidth="1.4" strokeLinecap="round" strokeLinejoin="round" aria-hidden="true">
              <path d="M2.5 6a3.5 3.5 0 1 0 1-2.5M2.5 1.8v2h2" />
            </svg>
          </button>
        )}
        <button
          type="button"
          className="clu-sw-keycap"
          data-recording={isRecording}
          data-empty={!now?.accelerator}
          aria-label={`${e.title}: ${now?.accelerator ? formatChord(now.accelerator) : 'no shortcut'}. Click to record a new one.`}
          onClick={() => {
            setNote(null)
            setRecording(isRecording ? null : e.id)
          }}
          onBlur={() => setRecording((r) => (r === e.id ? null : r))}
        >
          {isRecording ? 'Type shortcut' : display(now)}
        </button>
        {mine && (
          <div className="clu-sw-sc-note" role="alert">
            {mine.kind === 'modifier' && <span>Use ⌘, ⌃ or ⌥ with the key.</span>}
            {mine.kind === 'reserved' && <span>macOS keeps {formatChord(mine.chord)} for itself.</span>}
            {mine.kind === 'conflict' && mine.owner && (
              <>
                <span>
                  {formatChord(mine.chord)} is used by {mine.owner.title}.
                </span>
                {e.id !== NOTCH_COMMAND_BAR_ID && <Button onClick={() => assign(e.id, mine.chord, mine.owner)}>Replace</Button>}
                <Button variant="plain" onClick={() => setNote(null)}>
                  Cancel
                </Button>
              </>
            )}
          </div>
        )}
      </li>
    )
  }

  return (
    <div className="clu-sw-shortcuts">
      <div className="clu-sw-sc-basics">
        <span>Start with the basics</span>
        <Button variant="primary" onClick={() => setBasics(true)}>
          <span className="clu-sw-sc-basics-glyph" aria-hidden="true">
            ⌘
          </span>
          Learn the Essential Shortcuts
        </Button>
      </div>
      <section className="clu-group clu-sw-sc-list" aria-label="Shortcuts">
        <label className="clu-sw-sc-search">
          <svg width="16" height="16" viewBox="0 0 16 16" fill="none" stroke="currentColor" strokeWidth="1.5" strokeLinecap="round" aria-hidden="true">
            <circle cx="7" cy="7" r="4.6" />
            <path d="m10.4 10.4 3.4 3.4" />
          </svg>
          <input type="search" value={query} placeholder="Type a feature name or shortcut…" aria-label="Search shortcuts" onChange={(e) => setQuery(e.currentTarget.value)} />
        </label>
        <div className="clu-sw-sc-scroll">
          {changed.length > 0 && (
            <>
              <h3 className="clu-sw-sc-group">Custom Shortcuts</h3>
              <ul aria-label="Custom shortcuts">{changed.map((e) => row(e))}</ul>
            </>
          )}
          {rest.length > 0 && (
            <>
              <h3 className="clu-sw-sc-group">Default Shortcuts</h3>
              <ul aria-label="Default shortcuts">{rest.map((e) => row(e))}</ul>
            </>
          )}
          {profiles.length > 1 && !query.trim() && (
            <div className="clu-sw-sc-profile">
              <span>Tabs of the profile</span>
              <Select aria-label="Profile whose tabs are listed" value={tabProfile ?? ownProfile ?? ''} onChange={(e) => setPicked(e.target.value)}>
                {profiles.map((p) => (
                  <option key={p.id} value={p.id}>
                    {p.name}
                  </option>
                ))}
              </Select>
              {tabProfile && <p>A key opens its tab in a window that shows this profile.</p>}
            </div>
          )}
          {tabGroups.map((g) => (
            <Fragment key={g.label}>
              <h3 className="clu-sw-sc-group">{g.label}</h3>
              <ul aria-label={g.label}>{g.rows.map((t) => row(t.entry, t.where))}</ul>
            </Fragment>
          ))}
          {shown.length === 0 && tabGroups.length === 0 && <p className="clu-sw-sc-empty">No action matches “{query.trim()}”.</p>}
        </div>
      </section>
      <aside className="clu-sw-sc-side">
        <div className="clu-sw-sc-art" aria-hidden="true">
          <span>⌘</span>
          <span>
            <svg width="32" height="32" viewBox="0 0 32 32" fill="none" stroke="currentColor" strokeWidth="2.6" strokeLinecap="round">
              <circle cx="16" cy="16" r="12.5" />
              <path d="M11.5 13v1M20.5 13v1M10.5 19.5c3 3.4 8 3.4 11 0" />
            </svg>
          </span>
        </div>
        <h2>Custom Shortcuts</h2>
        <p>Change shortcuts for your favorite actions, and even choose whether Rio or a website takes priority.</p>
        {(error || priority.error) && (
          <p className="clu-settings-error" role="alert">
            {error ?? priority.error}
          </p>
        )}
        <div className="clu-sw-sc-actions">
          <Button disabled={Object.keys(custom).length === 0} onClick={() => setConfirmReset(true)}>
            Reset All Shortcuts
          </Button>
          <div className="clu-sw-sc-more">
            <button type="button" className="clu-sw-sc-more-button" aria-label="More" aria-haspopup="menu" aria-expanded={more} onClick={() => setMore((m) => !m)}>
              <svg width="14" height="4" viewBox="0 0 14 4" fill="currentColor" aria-hidden="true">
                <circle cx="2" cy="2" r="1.5" />
                <circle cx="7" cy="2" r="1.5" />
                <circle cx="12" cy="2" r="1.5" />
              </svg>
            </button>
            {more && (
              <PriorityMenu
                value={priority.value === 'browser' ? 'browser' : 'page'}
                onPick={(v) => {
                  setMore(false)
                  void priority.set(v)
                }}
                onClose={closeMore}
              />
            )}
          </div>
        </div>
      </aside>
      {basics && (
        <div className="clu-sw-scrim">
          <Dialog title="Essential Shortcuts" onCancel={() => setBasics(false)}>
            <ul className="clu-sw-sc-essentials" aria-label="Essential shortcuts">
              {ESSENTIAL_SHORTCUTS.map((id) => byId.get(id)).map(
                (e) =>
                  e && (
                    <li key={e.id}>
                      <span>{e.title}</span>
                      <kbd className="clu-sw-keycap" data-empty={!e.accelerator}>
                        {display(e)}
                      </kbd>
                    </li>
                  )
              )}
            </ul>
            <div className="clu-dialog-actions">
              <Button variant="primary" onClick={() => setBasics(false)}>
                Done
              </Button>
            </div>
          </Dialog>
        </div>
      )}
      {confirmReset && (
        <div className="clu-sw-scrim">
          <Dialog title="Reset all shortcuts?" onCancel={() => setConfirmReset(false)}>
            <p className="clu-dialog-body">Every action gets its own shortcut back, and your changes are removed.</p>
            <div className="clu-dialog-actions">
              <Button onClick={() => setConfirmReset(false)}>Cancel</Button>
              <Button
                variant="primary"
                onClick={() => {
                  setConfirmReset(false)
                  setNote(null)
                  write({})
                }}
              >
                Reset All
              </Button>
            </div>
          </Dialog>
        </div>
      )}
    </div>
  )
}
