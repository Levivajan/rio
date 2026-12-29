// Command bar state. Holds what was
// typed, the inline completion, the selected result key, the actions-only filter and the rows deleted this session;
// ranks with src/shared/command/rank.ts and merges history, actions and suggestions as they arrive. The view only
// renders what this hook returns and forwards input, key and pointer events.
import { useCallback, useEffect, useMemo, useReducer, useRef, useState } from 'react'
import type { ActionRow } from '../../../shared/ipc/command'
import type { CommandResult, SpaceIcon } from '../../../shared/types'
import { matchActions, namesQueryAtWord } from '../../../shared/command/actions'
import { ASSISTANTS, askUrl, assistantById, assistantByPrefix, firstResultUrl, offersAsk, type Assistant, type AssistantId } from '../../../shared/command/ask'
import { classifyInput, MAX_INPUT } from '../../../shared/command/classify'
import { contextRows, type ContextRow } from '../../../shared/command/context'
import { MAX_SUGGEST_QUERY } from '../../../shared/command/limits'
import { effectiveEntry, SHORTCUTS_KEY } from '../../../shared/shortcuts'
import { SHORT_NAMES_KEY, shortNamesOf } from '../../../shared/shortNames'
import { buildHistoryIndex, buildTabIndex, rank, RECENT_TABS_KEY, suggestionRows, tabEntries, type Completion, type HistoryIndex, type LearnedPick, type RankedRow, type RankState } from '../../../shared/command/rank'
import { urlTextOf } from '../../../shared/command/match'
import { normalizeForDedupe } from '../../../shared/url'
import { DEFAULT_ENGINE_ID, isEngineId } from '../../../shared/search/engines'
import { AI, aiOn } from '../../../shared/ai'
import { BETA_SKILLS, betaOn, handoffText, type SkillId } from '../../../shared/command/skills'
import { skillRows } from './skills'
import { invoke } from '../../common/invoke'
import { useCluState } from '../../common/useCluState'
import { applyIndexDelta, dropUrls, emptyHistoryCache } from './historyCache'
import { archivedPages, libraryRows, librarySearchOn, openLibraryHit, useLibrarySearch, type LibraryHit } from './library'
import { clu } from '../../common/clu'

export type Disposition = 'default' | 'new-tab' | 'split'
export type BarGroup = RankedRow['group'] | 'actions' | 'ask' | 'skills' | 'library'
export interface BarRow extends Omit<RankedRow, 'group'> {
  group: BarGroup
  /** The Ask row's assistant. */
  ask?: AssistantId
  /** Shortcut hint of an action row, as written in the command table (`Cmd+Shift+C`). */
  accelerator?: string
  /** An action row whose title or alias equals the query. */
  exact?: boolean
  /** A contextual action: its verb is the title, its path chip follows. */
  context?: ContextRow
  /** The space a Switch to or Move tab to row names: the row draws its icon. */
  space?: { name: string; icon: SpaceIcon }
  /** A skill row (beta.skills): its glyph, prompt and the assistant that answers long pages. */
  skill?: { id: SkillId; glyph: string; prompt: string; via: string }
  /** A Library row (beta.librarySearch): what it opens, and the header it sits under. */
  library?: LibraryHit
  /** An archived page's address, for its favicon. */
  archivedUrl?: string
  groupLabel?: string
}
/** What a skill answered in the bar: the on-device model's reply, or a note when there was nothing to read. */
export interface SkillAnswer {
  title: string
  text: string
  /** Still waiting on the browser. */
  busy: boolean
  /** A page too long for the on-device model: Return sends its text to the Ask assistant at this URL. */
  handoff?: string
}
/** How the last edit changed the input, read from the native input event by the view. */
export interface InputMeta {
  /** One character was typed at the end of the input (no paste, no edit in the middle). */
  insertedAtEnd: boolean
  /** The edit is part of an IME composition. */
  composing: boolean
}
export interface KeyLike {
  key: string
  metaKey?: boolean
  altKey?: boolean
  ctrlKey?: boolean
  shiftKey?: boolean
  preventDefault(): void
}

/** The list never shows more rows than this, and never scrolls. */
export const MAX_ROWS = 5
/** Action rows next to other results. */
export const MAX_ACTIONS = 3
/** Typing pause before suggestions are asked for. */
const SUGGEST_DEBOUNCE_MS = 60
const NONE: readonly string[] = []
const NO_CONTEXT: ContextRow[] = []

/** Context rows are a few small plain objects, rebuilt from state on every patch. */
const sameJson = <T,>(a: T, b: T): boolean => a === b || JSON.stringify(a) === JSON.stringify(b)

type TabList = ReturnType<typeof tabEntries>

function sameTabList(a: TabList, b: TabList): boolean {
  if (a.activeSpaceId !== b.activeSpaceId || a.activeTabId !== b.activeTabId || a.entries.length !== b.entries.length) return false
  return a.entries.every((e, i) => {
    const f = b.entries[i]
    return !!f && e.tabId === f.tabId && e.spaceId === f.spaceId && e.url === f.url && e.title === f.title && e.name === f.name && e.pinned === f.pinned && e.split === f.split && e.lastActiveAt === f.lastActiveAt && e.containerId === f.containerId
  })
}
const NO_ACTIONS: readonly ActionRow[] = []
const NO_LEARNED: readonly LearnedPick[] = []
const NO_HISTORY = buildHistoryIndex([])
/** History rows this overlay view already holds; each open syncs only what changed since. */
const historyCache = emptyHistoryCache()

interface BarState {
  /** What the user typed; the input shows this plus the completion suffix. */
  typed: string
  /** The last edit typed one character at the end outside IME composition, so an inline completion may show. */
  complete: boolean
  /** Key of the selected row; null selects the first row. */
  selectedKey: string | null
  actionsOnly: boolean
  /** History URLs deleted in this session, hidden until the next sync drops them. */
  deleted: ReadonlySet<string>
  closing: boolean
  /** Bumped when a session starts or switches mode, so the view refocuses and selects the text. */
  resetSeq: number
  /** The assistant prompt Tab opened from its typed name (the field shows its chip), or null. */
  askMode: AssistantId | null
  /** The Ask row's assistant menu: open, and its highlighted item. */
  picker: { open: boolean; index: number }
  /** Up or Down moved the selection: the selected row's text replaces the input text (the first row keeps what was typed). */
  preview: boolean
  /** The list as it was when the keyboard first moved the selection. It holds still from there until the text changes:
   *  a late suggestion, history or action answer must not put another row under the selection. */
  held: HeldList | null
}

interface HeldList { rows: readonly BarRow[]; completion: Completion | null }

type Action =
  | { type: 'reset'; text: string; ask: AssistantId | null }
  | { type: 'input'; value: string; complete: boolean }
  | { type: 'select'; key: string | null; preview: boolean; hold?: HeldList }
  | { type: 'dropCompletion' }
  | { type: 'acceptCompletion'; text: string }
  | { type: 'actionsOnly'; on: boolean }
  | { type: 'deleted'; url: string; nextKey: string | null }
  | { type: 'undeleted'; url: string }
  | { type: 'closing' }
  | { type: 'askMode'; id: AssistantId | null }
  | { type: 'askRow'; hold: HeldList }
  | { type: 'picker'; open: boolean; index: number }

const PICKER_CLOSED = { open: false, index: 0 } as const
const initial = (text: string): BarState => ({
  typed: text,
  complete: false,
  selectedKey: null,
  actionsOnly: false,
  deleted: new Set(),
  closing: false,
  resetSeq: 0,
  askMode: null,
  picker: PICKER_CLOSED,
  preview: false,
  held: null
})

function reducer(s: BarState, a: Action): BarState {
  switch (a.type) {
    case 'reset':
      return { ...initial(a.text), deleted: s.deleted, resetSeq: s.resetSeq + 1, askMode: a.ask }
    case 'input':
      // A new query preselects the first row again.
      return { ...s, typed: a.value.slice(0, MAX_INPUT), complete: a.complete, selectedKey: null, picker: PICKER_CLOSED, preview: false, held: null }
    case 'select':
      return { ...s, selectedKey: a.key, preview: a.preview, held: s.held ?? a.hold ?? null }
    case 'dropCompletion':
      return { ...s, complete: false, held: null }
    case 'acceptCompletion':
      return { ...s, typed: a.text, complete: false, preview: false, held: null }
    case 'actionsOnly':
      return { ...s, actionsOnly: a.on, selectedKey: null, preview: false, held: null }
    case 'deleted':
      return { ...s, deleted: new Set([...s.deleted, a.url]), selectedKey: a.nextKey }
    case 'undeleted':
      return { ...s, deleted: new Set([...s.deleted].filter((url) => url !== a.url)) }
    case 'closing':
      return { ...s, closing: true, picker: PICKER_CLOSED }
    case 'askMode':
      // The prompt starts empty: the assistant's name was the way in, not the question.
      return { ...s, askMode: a.id, typed: a.id ? '' : s.typed, complete: false, selectedKey: null, picker: PICKER_CLOSED, preview: false, held: null }
    case 'askRow':
      return { ...s, selectedKey: ASK_KEY, preview: false, held: s.held ?? a.hold }
    case 'picker':
      return { ...s, picker: { open: a.open, index: a.index } }
  }
}

/** The Ask row's key: one per list. */
export const ASK_KEY = 'ask'
/** The row index the Ask row takes (after the top row and one result). */
const ASK_INDEX = 2

/** The row that asks `assistant` the text, or null for empty text. It is a navigate result: the browser checks the
 *  address again before it opens it. */
export function askRow(assistant: Assistant, text: string): BarRow | null {
  const url = askUrl(assistant, text)
  if (!url) return null
  return { key: ASK_KEY, group: 'ask', result: { kind: 'navigate', url }, title: text.trim(), url: '', titleRanges: [], urlRanges: [], ask: assistant.id }
}

/** What the input shows while a row is selected by Up or Down: a search's query, an action's title, a page's
 *  address; the Ask row keeps the typed text. */
export function rowText(row: BarRow, typed: string): string {
  if (row.group === 'ask') return typed
  // "Open Rio folder": the verb and the chip's last part.
  if (row.context) return `${row.context.verb} ${row.context.chip.split(' / ').at(-1) ?? ''}`
  switch (row.result.kind) {
    case 'search':
      return row.result.query
    case 'command':
    case 'provided':
    case 'action':
    case 'reload':
      return row.title
    default:
      return row.url || row.title
  }
}

/** A palette row as main sends it ({ id, title }) with its aliases and chord from this overlay's copy of the table,
 *  the chord as the user set it in Settings, Shortcuts. */
function withTableFields(a: ActionRow, custom: unknown): ActionRow {
  if (a.providerId) return a
  const entry = effectiveEntry(a.id, custom)
  if (!entry) return a
  return { ...a, ...(!a.aliases && entry.aliases?.length ? { aliases: [...entry.aliases] } : {}), ...(!a.accelerator && entry.accelerator ? { accelerator: entry.accelerator } : {}) }
}

const TOGGLE_PIN = 'tabs.togglePin'

/** A contextual row: Cmd+D's command for Move to Today, an overlay-run action for Open and Pin to. */
function contextRow(c: ContextRow, custom: unknown): BarRow {
  const accelerator = c.run.kind === 'togglePin' ? effectiveEntry(TOGGLE_PIN, custom)?.accelerator : undefined
  const result: CommandResult = c.run.kind === 'togglePin' ? { kind: 'command', id: TOGGLE_PIN } : { kind: 'action', actionId: c.key }
  return { key: c.key, group: 'actions', result, title: c.verb, url: '', titleRanges: [], urlRanges: [], context: c, ...(accelerator ? { accelerator } : {}) }
}

/** Contextual rows join the list: the first one ahead of a plain search top row (else after the top row),
 *  the rest after the top row. Cmd+D's generic Pin or Unpin row goes when Move to Today shows. */
function withContext(list: readonly BarRow[], context: readonly BarRow[]): BarRow[] {
  if (context.length === 0) return [...list]
  const pinRow = context.some((r) => r.result.kind === 'command' && r.result.id === TOGGLE_PIN)
  const rest = list.filter((r) => !(pinRow && r.group === 'actions' && r.result.kind === 'command' && r.result.id === TOGGLE_PIN))
  const top = rest[0]
  if (top?.group === 'top' && top.result.kind === 'search') return [context[0] as BarRow, top, ...context.slice(1), ...rest.slice(1)]
  // The top rows (a tab or page, then the plain search for the typed text) stay first.
  let at = 0
  while (rest[at]?.group === 'top') at++
  return [...rest.slice(0, at), ...context, ...rest.slice(at)]
}

/** A Library row as a bar row: it runs in the overlay (openLibraryHit), its date where a page shows its address. */
function libraryBarRow(r: ReturnType<typeof libraryRows>[number]): BarRow {
  return { key: r.key, group: 'library', result: { kind: 'action', actionId: r.key }, title: r.title, url: r.when, titleRanges: [], urlRanges: [], library: r.hit, groupLabel: r.label }
}

/** Library rows go after the leading top and contextual rows (never first: Enter keeps doing what was typed),
 *  ahead of tabs and history. */
function withLibrary(list: readonly BarRow[], lib: readonly BarRow[]): BarRow[] {
  if (lib.length === 0) return [...list]
  let at = 0
  while (list[at] && (list[at]?.group === 'top' || list[at]?.context)) at++
  return [...list.slice(0, at), ...lib, ...list.slice(at)]
}

/** An archived tab as a page row; it runs in the overlay (openLibraryHit). */
function archivedBarRow(p: ReturnType<typeof archivedPages>[number]): BarRow {
  const key = `archived:${p.archiveId}`
  return { key, group: 'history', result: { kind: 'action', actionId: key }, title: p.title, url: urlTextOf(p.url), titleRanges: [], urlRanges: [], library: { kind: 'archived', archiveId: p.archiveId }, archivedUrl: p.url, badge: 'Restore' }
}

/** Archived pages join the history: one in the list as a history row takes that row's place (restoring brings back its
 *  own back and forward pages), the rest follow it, ahead of the engine's suggestions. The top rows stay. */
function withArchived(list: readonly BarRow[], pages: readonly ReturnType<typeof archivedPages>[number][]): BarRow[] {
  if (pages.length === 0) return [...list]
  const left = new Map(pages.map((p) => [p.norm, p]))
  for (const r of list) if (r.group === 'top' && (r.result.kind === 'history' || r.result.kind === 'navigate')) left.delete(normalizeForDedupe(r.result.url))
  const out = list.map((r) => {
    const page = r.group === 'history' && r.result.kind === 'history' ? left.get(normalizeForDedupe(r.result.url)) : undefined
    if (!page) return r
    left.delete(page.norm)
    return archivedBarRow(page)
  })
  const at = out.findIndex((r) => r.group === 'suggestions')
  out.splice(at < 0 ? out.length : at, 0, ...[...left.values()].map(archivedBarRow))
  return out
}

/** The providers whose token is a space id (clu_command_bar.h kSpacesProvider, kMoveTabProvider, kOpenInSpaceProvider). */
const SPACE_PROVIDERS: ReadonlySet<string> = new Set(['spaces', 'tabs.moveTab', 'tabs.openInSpace'])

function actionRow(a: ActionRow, spaces: Readonly<Record<string, { name: string; icon: SpaceIcon } | undefined>>): BarRow {
  const result: CommandResult = a.providerId && a.token ? { kind: 'provided', providerId: a.providerId, token: a.token } : { kind: 'command', id: a.id }
  const key = a.providerId ? `provided:${a.providerId}:${a.token ?? ''}` : `command:${a.id}`
  const space = a.providerId && a.token && SPACE_PROVIDERS.has(a.providerId) ? spaces[a.token] : undefined
  return {
    key,
    group: 'actions',
    result,
    title: a.title,
    url: a.subtitle ?? '',
    titleRanges: [],
    urlRanges: [],
    ...(a.accelerator ? { accelerator: a.accelerator } : {}),
    ...(a.exact ? { exact: true } : {}),
    ...(space ? { space: { name: space.name, icon: space.icon } } : {})
  }
}

/** Ranked rows with action rows placed after the tabs and suggestions appended, at most MAX_ROWS. An action whose
 *  title or alias is exactly the query goes first, so typing "Toggle Sidebar" and Enter runs it; the search row
 *  stays one Down away. */
function compose(ranked: readonly RankedRow[], actions: readonly BarRow[], suggestions: readonly RankedRow[], deleted: ReadonlySet<string>): BarRow[] {
  const visible = ranked.filter((r) => !r.historyUrl || !deleted.has(r.historyUrl))
  let at = visible.length
  while (at > 0 && visible[at - 1]?.group === 'history') at--
  const seen = new Set(visible.map((r) => r.key))
  const extra = actions.filter((r) => !seen.has(r.key))
  const exact = extra.filter((r) => r.exact).slice(0, 1).map((r) => ({ ...r, group: 'top' as const }))
  const rest = exact.length ? extra.filter((r) => r.key !== exact[0]?.key) : extra
  return [...exact, ...visible.slice(0, at), ...rest, ...visible.slice(at), ...suggestions.filter((r) => !r.historyUrl || !deleted.has(r.historyUrl))].slice(0, MAX_ROWS)
}

/** The index in `rows` (what is left of `held`) of the row that takes the place of `key`: the next one still there, else
 *  the last. */
function nextHeld(held: readonly BarRow[], rows: readonly BarRow[], key: string): number {
  const from = held.findIndex((r) => r.key === key)
  if (from < 0) return -1
  const left = new Map(rows.map((r, i) => [r.key, i]))
  for (const r of held.slice(from + 1)) {
    const i = left.get(r.key)
    if (i !== undefined) return i
  }
  return rows.length - 1
}

export function useCommandBar(windowId: string) {
  const session = useCluState((s) => s.windows[windowId]?.command ?? null)
  const spaces = useCluState((s) => s.spaces)
  // The bar's tab index: only the fields the matcher reads, so a background tab's loading or favicon patch keeps it.
  const tabList = useCluState((s) => tabEntries(s, windowId), sameTabList)
  const target = useCluState((s) => {
    const id = s.windows[windowId]?.command?.targetTabId
    return id ? s.tabs[id] : undefined
  })
  const currentUrl = target?.url ?? null
  // The page typed in a container's tab, or in a space whose new tabs open in one, belongs to that container.
  const editing = session?.mode === 'edit-url' && target ? target.containerId : undefined
  const spaceContainer = useCluState((s) => s.spaces[s.windows[windowId]?.activeSpaceId ?? '']?.containerId ?? undefined)
  const containerId = editing === undefined ? spaceContainer : editing
  const currentTitle = target ? (target.titleOverride ?? target.title) || null : null
  // The profile's engine labels the search rows; main reads the same setting when it runs one.
  const engineId = useCluState((s) => {
    const profileId = s.spaces[s.windows[windowId]?.activeSpaceId ?? '']?.profileId
    const id = profileId ? s.settings.byProfile[profileId]?.['search.engineId'] : undefined
    // An engine outside the bar's own five (a custom one) is a UUID here: the bar ranks as with the default one, and the
    // browser searches with the profile's real engine.
    return isEngineId(id) ? id : DEFAULT_ENGINE_ID
  })
  // The AI tab's switches and the Ask row's assistant (global settings).
  const askOn = useCluState((s) => aiOn(s.settings.global, AI.askRow))
  const instantLinks = useCluState((s) => aiOn(s.settings.global, AI.instantLinks))
  const storedAssistant = useCluState((s) => assistantById(s.settings.global[AI.askAssistant]).id)
  /** A pick on its way to the browser shows at once; the state patch that follows replaces it. */
  const [picked, setPicked] = useState<AssistantId | null>(null)
  const assistant = assistantById(picked ?? storedAssistant)
  useEffect(() => {
    setPicked((p) => (p === storedAssistant ? null : p))
  }, [storedAssistant])
  const [st, dispatch] = useReducer(reducer, session?.initialText ?? '', initial)
  const skillsOn = useCluState((s) => betaOn(s.settings.global, BETA_SKILLS))
  const [skillAnswer, setSkillAnswer] = useState<SkillAnswer | null>(null)
  const [history, setHistory] = useState<HistoryIndex>(() => historyCache.built ?? NO_HISTORY)
  /** The last answer, with the session that asked: a new session starts without the old one's suggestions. */
  const [answered, setAnswered] = useState<{ sessionId: string | null; items: readonly string[] }>({ sessionId: null, items: NONE })
  const [learned, setLearned] = useState<readonly LearnedPick[]>(NO_LEARNED)
  const [actionPool, setActionPool] = useState<readonly ActionRow[]>(NO_ACTIONS)
  const custom = useCluState((s) => s.settings.global[SHORTCUTS_KEY])
  const recentTabs = useCluState((s) => s.settings.global[RECENT_TABS_KEY] !== false)
  const storedShortNames = useCluState((s) => s.settings.global[SHORT_NAMES_KEY])
  const shortNames = useMemo(() => shortNamesOf(storedShortNames), [storedShortNames])
  const prevRank = useRef<RankState | null>(null)
  const suggestRequest = useRef(0)
  const closed = useRef(false)
  /** The skill run whose reply may still land: Esc, typing, another run or a new session make older replies stale. */
  const skillRequest = useRef(0)
  /** History URLs deleted in this view; a sync answered before main applied the delete must not bring them back. */
  const deletedUrls = useRef(new Set<string>())
  const sessionId = session?.sessionId ?? null
  const suggestions = answered.sessionId === sessionId ? answered.items : NONE
  const libraryOn = useCluState((s) => librarySearchOn(s.settings.global))
  const profileId = useCluState((s) => s.spaces[s.windows[windowId]?.activeSpaceId ?? '']?.profileId ?? null)

  // Ask Assistant… opens on the assistant's prompt.
  const openAsk = session?.mode === 'ask' ? storedAssistant : null

  // A new session, or a mode switch in place, starts over from the session's text.
  useEffect(() => {
    closed.current = false
    skillRequest.current++
    setSkillAnswer(null)
    dispatch({ type: 'reset', text: session?.initialText ?? '', ask: openAsk })
  }, [sessionId, session?.mode, session?.initialText, session?.targetTabId, openAsk])

  // History arrives after the first frame; tab, search and navigate rows render from state right away. The sync starts
  // once that frame is presented (two frames after commit), so a full first sync of 10,000 rows never delays the open.
  useEffect(() => {
    if (!sessionId) return
    let live = true
    let frame = requestAnimationFrame(() => {
      frame = requestAnimationFrame(() => {
        const request = ++historyCache.asked
        void invoke(clu().command.syncIndex({ sinceRev: historyCache.rev })).then((r) => {
          if (!r.ok) return
          applyIndexDelta(historyCache, r.value, request)
          const built = dropUrls(historyCache, deletedUrls.current)
          if (!live) return
          setHistory(built)
          setLearned(Array.isArray(r.value.learned) ? r.value.learned : NO_LEARNED)
        })
      })
    })
    return () => {
      live = false
      cancelAnimationFrame(frame)
    }
  }, [sessionId])

  const query = st.typed.trim()
  const searching = !st.actionsOnly && !st.askMode
  // A pane and a Mini window's page open an address; an archived tab comes back as a tab.
  const archivedOn = searching && (libraryOn || session?.mode === 'new-tab' || session?.mode === 'edit-url')
  const library = useLibrarySearch({ files: libraryOn && searching, archived: archivedOn }, sessionId, profileId, query)

  // Engine suggestions after a short pause in typing; only the newest request's answer is kept.
  useEffect(() => {
    const requestId = ++suggestRequest.current
    // The last answer stays listed until the next one arrives, so the list does not shrink and grow on every key.
    if (!sessionId || st.actionsOnly || !query || query.length > MAX_SUGGEST_QUERY) {
      setAnswered({ sessionId: null, items: NONE })
      return
    }
    const timer = setTimeout(() => {
      void invoke(clu().command.suggest({ sessionId, requestId, query })).then((r) => {
        if (r.ok && r.value.requestId === suggestRequest.current) setAnswered({ sessionId, items: r.value.items })
      })
    }, SUGGEST_DEBOUNCE_MS)
    return () => clearTimeout(timer)
  }, [query, sessionId, st.actionsOnly])

  // Main lists every action the window offers once per session (the palette commands it can run and the providers'
  // rows); the bar matches them on each keystroke with the shared matcher, so no keystroke waits on main.
  useEffect(() => {
    setActionPool(NO_ACTIONS)
    if (!sessionId) return
    let live = true
    void invoke(clu().command.actions({ sessionId, query: '' })).then((r) => {
      if (live && r.ok && Array.isArray(r.value)) setActionPool(r.value)
    })
    return () => {
      live = false
    }
  }, [sessionId])

  // The actions-only filter lists them for any query; next to other results they need the query at a word start.
  const actions = useMemo<readonly ActionRow[]>(() => {
    const q = query.slice(0, MAX_SUGGEST_QUERY)
    const matched = matchActions(
      actionPool.map((a) => withTableFields(a, custom)),
      q
    )
    return st.actionsOnly ? matched : matched.filter((a) => namesQueryAtWord(a, q))
  }, [actionPool, custom, query, st.actionsOnly])

  const openTabs = useMemo(() => new Set(tabList.entries.map((e) => e.tabId)), [tabList])
  const tabIndex = useMemo(() => buildTabIndex(tabList.entries, { activeSpaceId: tabList.activeSpaceId, activeTabId: tabList.activeTabId }), [tabList])

  const ranked = useMemo(() => {
    if (!session) return null
    const out = rank(
      {
        text: st.typed,
        mode: session.mode,
        engineId,
        ...(session.engineName ? { engineName: session.engineName } : {}),
        ...(containerId === undefined ? {} : { containerId }),
        tabs: tabIndex,
        history,
        targetTabId: session.targetTabId,
        currentUrl,
        currentTitle,
        complete: st.complete,
        learned,
        shortNames,
        recentTabs
      },
      prevRank.current
    )
    prevRank.current = out.state
    return out
  }, [st.typed, st.complete, session, tabIndex, history, learned, shortNames, recentTabs, currentUrl, currentTitle, containerId, engineId])

  const contextQuery = st.actionsOnly || st.askMode ? null : query.slice(0, MAX_SUGGEST_QUERY)
  const contextList = useCluState((s) => (contextQuery === null ? NO_CONTEXT : contextRows(s, windowId, contextQuery)), sameJson)
  const context = useMemo<BarRow[]>(() => contextList.map((c) => contextRow(c, custom)), [contextList, custom])

  const modeAssistant = st.askMode ? assistantById(st.askMode) : null
  /** The list for what is known now; `rows` is this until the keyboard moves the selection. */
  const live = useMemo<BarRow[]>(() => {
    if (!ranked) return []
    // The assistant prompt lists only its Ask row.
    if (modeAssistant) {
      const row = askRow(modeAssistant, st.typed)
      return row ? [row] : []
    }
    const skills = skillRows(st.typed, skillsOn && !st.actionsOnly, assistant.name)
    if (skills) return skills.slice(0, MAX_ROWS)
    const actionRows = actions.map((a) => actionRow(a, spaces))
    if (st.actionsOnly) return actionRows.slice(0, MAX_ROWS)
    const found = compose(ranked.rows, actionRows.slice(0, MAX_ACTIONS), suggestionRows(suggestions, st.typed, ranked.rows, engineId), st.deleted)
    const composed = withContext(libraryOn ? found : withArchived(found, archivedPages(st.typed, library.archived, tabIndex.byNorm)), context)
    const list = (libraryOn ? withLibrary(composed, libraryRows(st.typed, library.files, library.archived, (id) => (id ? (spaces[id]?.name ?? null) : null)).map(libraryBarRow)) : composed).slice(0, MAX_ROWS)
    const ask = askOn && offersAsk(st.typed) ? askRow(assistant, st.typed) : null
    if (!ask) return list
    const at = Math.min(ASK_INDEX, list.length)
    return [...list.slice(0, at), ask, ...list.slice(at)].slice(0, MAX_ROWS)
  }, [ranked, actions, spaces, context, suggestions, st.actionsOnly, st.typed, st.deleted, engineId, askOn, assistant, modeAssistant, skillsOn, libraryOn, library.files, library.archived, tabIndex])

  const rows = useMemo<BarRow[]>(() => {
    if (!st.held) return live
    const now = new Map(live.map((r) => [r.key, r]))
    // A held row keeps its place and takes its new title; one whose tab, folder or history entry is gone leaves.
    const gone = (r: BarRow): boolean => {
      if (r.historyUrl && (st.deleted.has(r.historyUrl) || !historyCache.rows.has(r.historyUrl))) return true
      if (r.result.kind === 'tab') return !openTabs.has(r.result.tabId)
      return !!r.context && !contextList.some((c) => c.key === r.key)
    }
    return st.held.rows.filter((r) => !gone(r)).map((r) => now.get(r.key) ?? r)
    // `history` stands for historyCache.rows, which changes with it.
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [live, st.held, st.deleted, openTabs, contextList, history])

  const at = rows.findIndex((r) => r.key === st.selectedKey)
  /** The selected row, or the one that took its place when it left the held list. */
  const found = at < 0 && st.held && st.selectedKey !== null ? nextHeld(st.held.rows, rows, st.selectedKey) : at
  const active = rows.length === 0 ? -1 : Math.max(found, 0)
  // The first row is what Enter on the typed text does, so it shows the typed text.
  const preview = st.preview && active > 0 ? rows[active] : undefined
  const offered = st.held ? (rows[0]?.key === st.held.rows[0]?.key ? st.held.completion : null) : (ranked?.completion ?? null)
  const completion = st.actionsOnly || st.askMode || preview ? null : offered
  /** The assistant whose name was typed: the field's right side hints that Tab opens its prompt. */
  const tabAssistant = askOn && !st.actionsOnly && !st.askMode ? assistantByPrefix(st.typed) : null
  const text = preview ? rowText(preview, st.typed).slice(0, MAX_INPUT) : completion ? completion.text : st.typed
  /** What a keyboard move holds: the list on screen. */
  const hold: HeldList = { rows, completion: offered }

  const finishClose = useCallback(() => {
    if (closed.current || !sessionId) return
    closed.current = true
    void clu().command.close({ sessionId })
  }, [sessionId])

  /** Plays the close animation; the view calls finishClose when it ends. */
  const close = useCallback(() => dispatch({ type: 'closing' }), [])

  const execute = (result: CommandResult, disposition: Disposition) => {
    if (!sessionId || closed.current) return
    void clu().command.execute({ sessionId, result, disposition, input: st.typed.slice(0, MAX_INPUT) })
  }

  /** Runs a skill row: the on-device model's answer shows in the bar. A page too long for it offers the Ask assistant,
   *  which gets the prompt and the page text only when the user presses Return; without the model the bar says so. */
  const runSkill = (skill: NonNullable<BarRow['skill']>, title: string) => {
    if (!sessionId || closed.current || st.closing) return
    const request = ++skillRequest.current
    if (!skill.prompt) {
      // New Skill with nothing typed after the slash: the bar says how to write one.
      setSkillAnswer({ title, text: 'Type what Rio should do with this page after the slash, then press Return.', busy: false })
      return
    }
    setSkillAnswer({ title, text: '', busy: true })
    const ask = assistant
    void invoke(clu().command.runSkill({ sessionId, skillId: skill.id, prompt: skill.prompt })).then((r) => {
      if (closed.current || request !== skillRequest.current) return
      if (!r.ok || r.value.status === 'off') {
        setSkillAnswer(null)
        return
      }
      const v = r.value
      if (v.status === 'answer') setSkillAnswer({ title, text: v.text, busy: false })
      else if (v.status === 'empty') setSkillAnswer({ title, text: skill.id === 'translate' ? 'Select some text on the page first.' : 'This page has no text to read.', busy: false })
      else if (v.status === 'no-model') setSkillAnswer({ title, text: 'Skills need Apple Intelligence, which is not available on this Mac.', busy: false })
      else if (v.status === 'failed') setSkillAnswer({ title, text: 'Couldn’t answer this time. Press Return to try again.', busy: false })
      else if (v.status === 'handoff') {
        const url = askUrl(ask, handoffText(skill.prompt, v.text))
        setSkillAnswer(
          url
            ? { title, text: `This page is too long to read on this Mac. Press Return to send its text to ${ask.name} in a new tab.`, busy: false, handoff: url }
            : { title, text: 'This page is too long to read on this Mac.', busy: false }
        )
      }
    })
  }

  const run = (index: number, disposition: Disposition = 'default') => {
    const row = rows[index]
    if (row?.skill) {
      runSkill(row.skill, row.title)
      return
    }
    if (row?.library) {
      if (!sessionId || closed.current || st.closing) return
      openLibraryHit(row.library)
      close()
      return
    }
    const local = row?.context?.run
    if (local && local.kind !== 'togglePin') {
      if (!sessionId || closed.current || st.closing) return
      // Open shows the folder's tabs in the sidebar; Pin to moves the active tab to the folder's end.
      if (local.kind === 'openFolder') void clu().folders.setCollapsed({ folderId: local.folderId, collapsed: false })
      else void clu().tabs.move({ nodeId: local.tabId, target: { section: 'pinned', spaceId: local.spaceId, parentId: local.folderId, index: local.index }, ask: true })
      close()
      return
    }
    if (row) execute(row.result, disposition)
  }

  /** Shift+Enter ("Open Top Result"): a web search opens the engine's first result. The selected suggestion's
   *  query, else the typed query; anything else runs as Enter does. */
  const runFirstResult = (disposition: Disposition) => {
    const row = rows[active]
    const typed = classifyInput(st.typed)
    const query = row?.result.kind === 'search' ? row.result.query : row?.group !== 'ask' && typed.kind === 'search' ? typed.query : null
    const url = query ? firstResultUrl(engineId, query) : null
    if (url) execute({ kind: 'navigate', url }, disposition)
    else run(active, disposition)
  }

  /** Saves the Ask row's assistant; it stays until the next pick. */
  const pick = (id: AssistantId) => {
    setPicked(id)
    dispatch({ type: 'picker', open: false, index: 0 })
    dispatch({ type: 'select', key: ASK_KEY, preview: false })
    void invoke(clu().settings.set({ key: AI.askAssistant, scope: 'global', value: id })).then((r) => {
      if (!r.ok) setPicked(null)
    })
  }
  const openPicker = () => dispatch({ type: 'picker', open: true, index: Math.max(0, ASSISTANTS.findIndex((a) => a.id === assistant.id)) })
  const closePicker = () => dispatch({ type: 'picker', open: false, index: 0 })

  /** Deletes a history or past-search row from history and drops it from the list. */
  const remove = (index: number) => {
    const row = rows[index]
    if (!row?.historyUrl) return
    const next = rows[index + 1] ?? rows[index - 1]
    const url = row.historyUrl
    const cached = historyCache.rows.get(url)
    void invoke(clu().command.deleteEntry({ url })).then((r) => {
      if (r.ok) return
      // Main kept the entry (a policy forbids deleting history): the row comes back.
      deletedUrls.current.delete(url)
      if (cached) setHistory(applyIndexDelta(historyCache, { rev: historyCache.rev, full: false, upserts: [cached], deletes: [] }))
      dispatch({ type: 'undeleted', url })
    })
    deletedUrls.current.add(url)
    setHistory(dropUrls(historyCache, [url]))
    dispatch({ type: 'deleted', url, nextKey: index === active ? (next?.key ?? null) : st.selectedKey })
  }

  const move = (by: number) => {
    if (rows.length === 0) return
    const next = (active + by + rows.length) % rows.length
    dispatch({ type: 'select', key: rows[next]?.key ?? null, preview: !st.actionsOnly && !st.askMode, hold })
  }

  const input = (value: string, meta: InputMeta) => {
    skillRequest.current++
    if (skillAnswer) setSkillAnswer(null)
    dispatch({ type: 'input', value, complete: meta.insertedAtEnd && !meta.composing })
  }

  const keyDown = (e: KeyLike) => {
    const plain = !e.metaKey && !e.altKey && !e.ctrlKey
    if (st.closing) {
      e.preventDefault()
      return
    }
    // The assistant menu takes Up, Down, Enter, Space and Escape while it is open; any other key closes it.
    if (st.picker.open) {
      const n = ASSISTANTS.length
      if (e.key === 'ArrowDown' || e.key === 'ArrowUp') {
        e.preventDefault()
        dispatch({ type: 'picker', open: true, index: (st.picker.index + (e.key === 'ArrowDown' ? 1 : -1) + n) % n })
        return
      }
      if (e.key === 'Enter' || e.key === ' ') {
        e.preventDefault()
        const a = ASSISTANTS[st.picker.index]
        if (a) pick(a.id)
        return
      }
      if (e.key === 'Escape') {
        e.preventDefault()
        closePicker()
        return
      }
      closePicker()
    }
    const onAsk = rows[active]?.group === 'ask'
    if (e.key === 'ArrowDown' && e.altKey && !e.metaKey && !e.ctrlKey && onAsk && !st.askMode) {
      e.preventDefault()
      openPicker()
    } else if (e.key === 'Enter' && e.shiftKey && instantLinks && !st.actionsOnly && !st.askMode) {
      e.preventDefault()
      runFirstResult(e.metaKey ? 'new-tab' : e.altKey ? 'split' : 'default')
    } else if (e.key === 'Backspace' && plain && st.askMode && !st.typed) {
      e.preventDefault()
      dispatch({ type: 'askMode', id: null })
    } else if (e.key === 'Backspace' && e.metaKey && e.altKey) {
      e.preventDefault()
      remove(active)
    } else if ((e.key === 'Backspace' || e.key === 'Delete') && plain && completion) {
      // Only the selected completion goes; what was typed stays.
      e.preventDefault()
      dispatch({ type: 'dropCompletion' })
    } else if (e.key === 'Backspace' && plain && st.actionsOnly && !st.typed) {
      e.preventDefault()
      dispatch({ type: 'actionsOnly', on: false })
    } else if (e.key === 'Enter' && skillAnswer?.busy) {
      // A skill is reading the page: Return waits for it.
      e.preventDefault()
    } else if (e.key === 'Enter' && skillAnswer?.handoff) {
      // The user chose to send the page to the assistant.
      e.preventDefault()
      const url = skillAnswer.handoff
      skillRequest.current++
      setSkillAnswer(null)
      execute({ kind: 'navigate', url }, 'new-tab')
    } else if (e.key === 'Enter') {
      e.preventDefault()
      run(active, e.metaKey ? 'new-tab' : e.altKey ? 'split' : 'default')
    } else if (e.key === 'Escape' && skillAnswer) {
      // Esc leaves the answer (or the run still reading) for the list it came from; its reply no longer lands.
      e.preventDefault()
      skillRequest.current++
      setSkillAnswer(null)
    } else if (e.key === 'Escape') {
      e.preventDefault()
      close()
    } else if (e.key === 'ArrowDown' || e.key === 'ArrowUp') {
      e.preventDefault()
      move(e.key === 'ArrowDown' ? 1 : -1)
    } else if (e.ctrlKey && !e.metaKey && !e.altKey && (e.key === 'n' || e.key === 'p')) {
      e.preventDefault()
      move(e.key === 'n' ? 1 : -1)
    } else if (e.key === 'Tab' && !e.metaKey && !e.altKey && !e.ctrlKey) {
      e.preventDefault()
      // Tab on an assistant's typed name opens its prompt; on other text it jumps to the Ask row.
      if (tabAssistant && !e.shiftKey) dispatch({ type: 'askMode', id: tabAssistant.id })
      else if (completion && !e.shiftKey) dispatch({ type: 'acceptCompletion', text: completion.text })
      else if (!st.typed && !st.actionsOnly && !st.askMode && !e.shiftKey) dispatch({ type: 'actionsOnly', on: true })
      else if (!e.shiftKey && askOn && !st.actionsOnly && !st.askMode && !onAsk && offersAsk(st.typed)) dispatch({ type: 'askRow', hold })
      else move(e.shiftKey ? -1 : 1)
    } else if (completion && (e.key === 'ArrowRight' || e.key === 'End' || e.key === 'ArrowLeft' || e.key === 'Home')) {
      // Moving the caret keeps the completed text; the browser then moves the caret as usual.
      dispatch({ type: 'acceptCompletion', text: completion.text })
    }
  }

  return {
    session,
    text,
    /** Selected suffix of the input while an inline completion shows. */
    completionRange: completion ? ([st.typed.length, completion.text.length] as const) : null,
    rows,
    active,
    /** A skill's answer, shown in place of the list. */
    skillAnswer,
    actionsOnly: st.actionsOnly,
    /** The assistant prompt's assistant (the field's chip), or null. */
    askMode: modeAssistant,
    /** The assistant whose name was typed, for the field's "Tab" hint. */
    tabAssistant,
    /** The Ask row's assistant. */
    assistant,
    picker: st.picker,
    pick,
    togglePicker: () => (st.picker.open ? closePicker() : openPicker()),
    highlightPicker: (index: number) => dispatch({ type: 'picker', open: true, index }),
    closePicker,
    closing: st.closing,
    resetSeq: st.resetSeq,
    input,
    keyDown,
    hover: (index: number) => {
      const key = rows[index]?.key
      // The pointer's row runs on Enter, so the field drops the text of the row the keyboard was on.
      if (key && index !== active) dispatch({ type: 'select', key, preview: false })
    },
    run,
    remove,
    close,
    finishClose
  }
}

export type CommandBarModel = ReturnType<typeof useCommandBar>
