// The switch from another browser, shared by the first-run screen and Settings, General: one checkbox per
// item, one "Bring everything over" button, progress while it runs, then a summary with counts and the extensions
// to reinstall from the Chrome Web Store. Spaces and profiles always come over; everything else is a checkbox.
import { useEffect, useRef, useState, type CSSProperties } from 'react'
import type { ImportPreviewRow, ImportProfilePreview, ImportSkippedItem, ImportSpacePreview, SidebarImportResult } from '../../shared/ipc/data'
import { isSidebarResult, secretsSummary, sidebarSummary, SKIP_REASONS } from '../../shared/import-summary'
import type { CluState } from '../../shared/state'
import type { IpcResult } from '../../shared/ipc'
import { spaceLook } from '../ui/theme/layer'
import { clu } from './clu'
import { useCluState } from './useCluState'
import './switch-import.css'

export type SwitchItem = 'pinned' | 'favorites' | 'today' | 'history' | 'bookmarks' | 'passwords' | 'cookies' | 'searchEngine' | 'extensions' | 'autofill' | 'archive' | 'tweaks'

/** Every row of the list, in the order it shows; `fixed` rows always come over. */
export const SWITCH_ROWS: readonly { id: SwitchItem | 'spaces' | 'profiles'; label: string; fixed?: true }[] = [
  { id: 'spaces', label: 'Spaces, with their names, icons and theme colors', fixed: true },
  { id: 'profiles', label: 'Profiles', fixed: true },
  { id: 'pinned', label: 'Pinned tabs and folders' },
  { id: 'favorites', label: 'Favorites' },
  { id: 'today', label: 'Today tabs' },
  { id: 'archive', label: 'Archived tabs (last 90 days)' },
  { id: 'bookmarks', label: 'Bookmarks' },
  { id: 'history', label: 'History' },
  { id: 'passwords', label: 'Saved passwords' },
  { id: 'cookies', label: 'Sign-ins (cookies, site storage, permissions), so sites stay logged in' },
  { id: 'autofill', label: 'Saved addresses' },
  { id: 'searchEngine', label: 'Default search engine' },
  { id: 'tweaks', label: 'Its changes to sites, as Site tweaks (those with JavaScript arrive switched off)' },
  { id: 'extensions', label: 'Extensions, to reinstall from the Chrome Web Store' }
]

export const ALL_ITEMS: Record<SwitchItem, boolean> = {
  pinned: true,
  favorites: true,
  today: true,
  history: true,
  bookmarks: true,
  passwords: true,
  cookies: true,
  searchEngine: true,
  extensions: true,
  autofill: true,
  archive: true,
  tweaks: true
}

/** The progress line for the import state field, or null when no import runs. */
export function progressText(p: CluState['app']['import']): string | null {
  if (!p) return null
  // Both imports bring the saved passwords and sign-ins last (for Google Chrome).
  if (p.phase === 'keychain') return 'Waiting for keychain access… macOS asks you to allow it.'
  if (p.phase === 'secrets') return 'Importing passwords and sign-ins…'
  if (p.phase === 'site data') return 'Bringing over site data…'
  if (p.source === 'arc') {
    if (p.phase === 'history') return 'Importing history…'
    if (p.phase === 'extras') return 'Bringing over bookmarks, the search engine and extensions…'
    return p.phase === 'writing' ? 'Adding spaces and tabs…' : 'Reading the sidebar file…'
  }
  const what = p.phase === 'history' ? 'history' : 'bookmarks'
  return p.total > 0 ? `Importing ${what}… ${p.done.toLocaleString('en-US')} of ${p.total.toLocaleString('en-US')}` : `Reading ${what}…`
}

/** What each step of a running import is called on its tile. */
export const STEP_LABELS: Record<string, string> = {
  spaces: 'Spaces',
  pinned: 'Pinned tabs',
  favorites: 'Favorites',
  today: 'Today tabs',
  tabs: 'Open tabs',
  archive: 'Archived tabs',
  bookmarks: 'Bookmarks',
  history: 'History',
  extensions: 'Extensions',
  passwords: 'Passwords',
  cookies: 'Sign-ins',
  autofill: 'Addresses',
  tweaks: 'Site tweaks'
}
const STEP_STATES = { waiting: 'Waiting', working: 'Working…', done: 'Done', failed: 'Not allowed' }
const NO_STEPS: NonNullable<NonNullable<CluState['app']['import']>['steps']> = []

/** One tile for each thing the running import brings: waiting, working or done, and how much came so far. */
export function ImportTiles() {
  const steps = useCluState((s) => s.app.import?.steps ?? NO_STEPS)
  if (steps.length === 0) return null
  return (
    <ul className="clu-switch-tiles" aria-label="Import progress">
      {steps.map((s) => (
        <li key={s.id} data-state={s.state}>
          <span>{STEP_LABELS[s.id] ?? s.id}</span>
          <span>{s.count > 0 && s.state !== 'failed' ? s.count.toLocaleString('en-US') : STEP_STATES[s.state]}</span>
        </li>
      ))}
    </ul>
  )
}

const START_ERRORS: Record<string, string> = { busy: 'An import is already running.' }
const startError = (r: IpcResult<unknown> | null) => START_ERRORS[r && !r.ok ? (r.error.reason ?? '') : ''] ?? 'Rio couldn’t start the import.'
const NO_ITEMS = Object.fromEntries(Object.keys(ALL_ITEMS).map((k) => [k, false])) as Record<SwitchItem, boolean>

/** The checklist's state and the run. `previous` is detect's count of profiles an earlier import made. */
export function useSwitchImport(previous = 0) {
  const [items, setItems] = useState(ALL_ITEMS)
  const [running, setRunning] = useState(false)
  const [result, setResult] = useState<{ value: SidebarImportResult | null; text: string; error: boolean } | null>(null)
  // With an earlier import the run asks first, then replaces it. An import here counts as the earlier one.
  const [made, setMade] = useState(0)
  const [replacing, setReplacing] = useState<number | null>(null)
  const progress = useCluState((s) => (s.app.import?.source === 'arc' ? progressText(s.app.import) : null))
  const earlier = made > 0 ? made : previous
  // The file's spaces, read only when the user asks to choose; `left` holds the ones they unticked.
  const [spaces, setSpaces] = useState<ImportSpacePreview[] | 'loading' | 'failed' | null>(null)
  const [left, setLeft] = useState<ReadonlySet<string>>(new Set())
  // The file's profiles, and the ones whose passwords and sign-ins stay behind.
  const [profiles, setProfiles] = useState<ImportProfilePreview[]>([])
  const [locked, setLocked] = useState<ReadonlySet<string>>(new Set())
  const chosen = Array.isArray(spaces) ? spaces.filter((s) => !left.has(s.key)).map((s) => s.key) : []
  const noSpace = Array.isArray(spaces) && spaces.length > 0 && chosen.length === 0
  const chooseSpaces = async () => {
    setSpaces('loading')
    const r = await clu()
      .import.preview()
      .catch(() => null)
    setSpaces(r?.ok && r.value.error === null ? r.value.spaces : 'failed')
    setProfiles(r?.ok && r.value.error === null ? (r.value.profiles ?? []) : [])
  }
  const without = (key: string, on: boolean) => (was: ReadonlySet<string>) => {
    const next = new Set(was)
    if (on) next.delete(key)
    else next.add(key)
    return next
  }
  const toggleSpace = (key: string, on: boolean) => setLeft(without(key, on))
  const toggleProfile = (key: string, on: boolean) => setLocked(without(key, on))
  const wantsSecrets = items.passwords || items.cookies
  const secretProfiles = locked.size > 0 && wantsSecrets ? { secretProfiles: profiles.filter((p) => !locked.has(p.key)).map((p) => p.key) } : {}

  // Part of the file, or a file Rio just failed to read, never replaces the earlier import: what isn't brought again
  // would be gone for good. It is added to it instead (SidebarImportOptions::Replaces() holds the same rule).
  const someSpaces = left.size > 0 && chosen.length > 0
  const adds: ReplaceQuestion['adds'] = spaces === 'failed' ? 'unread' : someSpaces || 'secretProfiles' in secretProfiles ? 'part' : null

  const run = async (answered = false) => {
    if (!answered && earlier > 0) {
      setReplacing(earlier)
      return
    }
    const replace = answered && adds === null
    setReplacing(null)
    setRunning(true)
    setResult(null)
    // A call that rejects (its window went away) reads as an import that didn't start.
    const r = await clu()
      .import.run({ source: 'arc', ...items, ...(someSpaces ? { spaces: chosen } : {}), ...secretProfiles, ...(replace ? { replace: true } : {}) })
      .catch(() => null)
    if (r?.ok && isSidebarResult(r.value)) {
      setResult({ value: r.value, text: sidebarSummary(r.value), error: r.value.error !== null })
      if (r.value.profiles > 0) setMade(r.value.profiles)
    } else setResult({ value: null, text: startError(r), error: true })
    setRunning(false)
  }
  /** Only the passwords and sign-ins, into the profiles an earlier import made: nothing is replaced. */
  const retrySecrets = async () => {
    const was = result?.value ?? null
    setReplacing(null)
    setRunning(true)
    const r = await clu()
      .import.run({ source: 'arc', ...NO_ITEMS, passwords: items.passwords, cookies: items.cookies, secretsOnly: true, ...secretProfiles })
      .catch(() => null)
    if (r?.ok && isSidebarResult(r.value)) {
      // The first run's extensions and skipped list stay in the summary.
      const value = { ...r.value, extensions: was?.extensions ?? r.value.extensions, skippedItems: was?.skippedItems ?? r.value.skippedItems }
      setResult({ value, text: secretsSummary(r.value), error: r.value.error !== null })
    } else setResult({ value: was, text: startError(r), error: true })
    setRunning(false)
  }
  const toggle = (id: SwitchItem, on: boolean) => setItems((was) => ({ ...was, [id]: on }))
  const replace = () => void run(true)
  const keep = () => setReplacing(null)
  const question: ReplaceQuestion = { adds, everything: Object.values(items).every(Boolean) }
  const choice: SpaceChoice = { spaces, left, profiles, locked, items, toggle: toggleSpace, toggleProfile, choose: () => void chooseSpaces() }
  return { items, toggle, running, progress, result, run, replacing, question, replace, keep, choice, noSpace, retrySecrets, wantsSecrets }
}

/** What a re-import does with the earlier one: `adds` leaves it alone and says why, null replaces it. */
export interface ReplaceQuestion {
  adds: 'part' | 'unread' | null
  /** Every item of the checklist is ticked. */
  everything: boolean
}

/**
 * The question before a re-import: the earlier import's profiles, spaces and tabs go and come over fresh. With only
 * some spaces or profiles picked nothing goes, and what is new in them is added.
 */
export function SwitchReplaceAsk({ previous, question, replace, keep, secrets }: {
  previous: number
  question: ReplaceQuestion
  replace: () => void
  keep: () => void
  secrets?: (() => void) | undefined
}) {
  const goes =
    previous === 1
      ? 'The profile it made, with its spaces and tabs, is removed'
      : `The ${previous.toLocaleString('en-US')} profiles it made, with their spaces and tabs, are removed`
  const { adds, everything } = question
  return (
    <div className="clu-switch-replace" role="alertdialog" aria-label={adds ? 'Add to the previous import?' : 'Replace the previous import?'}>
      <p className="clu-switch-status">
        {adds === 'part'
          ? 'You imported before. What’s new in what you picked is added to that import, and nothing is removed. To replace it, tick every space and profile.'
          : adds === 'unread'
            ? 'You imported before. Rio couldn’t read the spaces just now, so it only adds what’s new and removes nothing.'
            : `You imported before. Replace it? ${goes} and ${everything ? 'everything comes' : 'only what you ticked comes'} over again.`}
      </p>
      <div className="clu-switch-replace-actions">
        <button type="button" className="clu-switch-get" onClick={keep}>
          Cancel
        </button>
        {secrets ? (
          <button type="button" className="clu-switch-get" onClick={secrets}>
            Only passwords and sign-ins
          </button>
        ) : null}
        <button type="button" className="clu-switch-get" onClick={replace}>
          {adds ? 'Add' : 'Replace'}
        </button>
      </div>
    </div>
  )
}

export function SwitchChecklist({ items, toggle, disabled }: { items: Record<SwitchItem, boolean>; toggle: (id: SwitchItem, on: boolean) => void; disabled: boolean }) {
  return (
    <fieldset className="clu-switch-list" disabled={disabled}>
      <legend className="clu-switch-legend">What comes over</legend>
      {SWITCH_ROWS.map((row) => (
        <label key={row.id} className="clu-switch-item">
          <input
            type="checkbox"
            checked={row.fixed ? true : items[row.id as SwitchItem]}
            disabled={row.fixed}
            onChange={row.fixed ? undefined : (e) => toggle(row.id as SwitchItem, e.currentTarget.checked)}
          />
          <span>{row.label}</span>
        </label>
      ))}
      {items.passwords || items.cookies ? <p className="clu-switch-note">macOS asks you once to allow Rio to read the other browser’s keychain key.</p> : null}
    </fieldset>
  )
}

/** A Reinstall row's state: `failed` offers the button again as Try again. */
export type ReinstallState = 'idle' | 'installing' | 'installed' | 'failed'

/** Each extension's row state and the click: Chromium's Web Store install prompt over the window; the row
 * turns to Installed when it lands, back to Reinstall when the user says no, Try again when the store fails. */
export function useReinstall() {
  const [rows, setRows] = useState<Record<string, ReinstallState>>({})
  const reinstall = async (id: string) => {
    setRows((r) => ({ ...r, [id]: 'installing' }))
    const res = await clu()
      .extensions.installFromStore({ id })
      .catch(() => null)
    const next: ReinstallState = res?.ok ? 'installed' : res?.error.reason === 'cancelled' ? 'idle' : 'failed'
    setRows((r) => ({ ...r, [id]: next }))
  }
  return { rows, reinstall }
}

/** What an import left out, by name and why, closed until the user opens it. */
export function SkippedList({ items }: { items: readonly ImportSkippedItem[] | undefined }) {
  if (!items || items.length === 0) return null
  return (
    <details className="clu-switch-skipped">
      <summary>Show what was skipped</summary>
      <ul aria-label="Skipped">
        {items.map((s, i) => (
          <li key={i}>
            <span title={s.title}>{s.title}</span>
            <span>{SKIP_REASONS[s.reason]}</span>
          </li>
        ))}
      </ul>
    </details>
  )
}

/** What the user picks once they ask to choose: the file's spaces, and whose passwords and sign-ins come along. */
export interface SpaceChoice {
  spaces: ImportSpacePreview[] | 'loading' | 'failed' | null
  left: ReadonlySet<string>
  profiles: ImportProfilePreview[]
  locked: ReadonlySet<string>
  items: Record<SwitchItem, boolean>
  toggle: (key: string, on: boolean) => void
  toggleProfile: (key: string, on: boolean) => void
  choose: () => void
}

const PREVIEW_ROWS = 6

function PreviewRows({ name, rows, count }: { name: string; rows: ImportPreviewRow[]; count: number }) {
  const shown = rows.slice(0, PREVIEW_ROWS)
  const more = count - shown.filter((r) => !r.folder).length
  return (
    <ul aria-label={name}>
      {shown.map((r, i) => (
        <li key={i} data-folder={r.folder || undefined} style={{ '--depth': Math.min(r.depth, 4) } as CSSProperties}>
          {r.icon ? `${r.icon} ` : ''}
          {r.title.trim() || 'Untitled'}
        </li>
      ))}
      {more > 0 ? <li className="clu-switch-more">{`${more.toLocaleString('en-US')} more`}</li> : null}
    </ul>
  )
}

/** One space as Rio's sidebar will show it: its theme, its profile's favorites, and the first rows of what is ticked. */
function SpacePreview({ space, profile, items }: { space: ImportSpacePreview; profile: ImportProfilePreview | undefined; items: SpaceChoice['items'] }) {
  const resolved = useCluState((s) => s.app.appearance.resolved)
  const { stops } = spaceLook({ theme: space.theme ?? null, color: 'blue' }, resolved)
  const favorites = items.favorites ? (profile?.favorites ?? []) : []
  return (
    <div className="clu-switch-mini" style={{ '--a': stops[0], '--b': stops[1], '--c': stops[2] } as CSSProperties}>
      {favorites.length > 0 ? (
        <ul className="clu-switch-favorites" aria-label="Favorites">
          {favorites.slice(0, 8).map((title, i) => (
            <li key={i} title={title}>
              {[...title.trim()][0]?.toUpperCase() ?? '·'}
            </li>
          ))}
        </ul>
      ) : null}
      {items.pinned && space.pinned > 0 ? <PreviewRows name="Pinned" rows={space.pinnedRows ?? []} count={space.pinned} /> : null}
      {items.today && space.today > 0 ? <PreviewRows name="Today" rows={space.todayRows ?? []} count={space.today} /> : null}
    </div>
  )
}

/**
 * The sidebar file's spaces with a checkbox each, listed once the user asks to choose; each with a small copy of the
 * sidebar it becomes, which follows the checklist above. With more than one profile, whose passwords come too.
 */
export function SwitchSpaces({ choice, disabled }: { choice: SpaceChoice; disabled: boolean }) {
  const { spaces, left, profiles, locked, items, toggle, toggleProfile, choose } = choice
  // The list opens under the checklist, often past the end of the view.
  const list = useRef<HTMLFieldSetElement>(null)
  const listed = Array.isArray(spaces)
  useEffect(() => {
    if (listed) list.current?.scrollIntoView?.({ block: 'nearest' })
  }, [listed])
  if (!Array.isArray(spaces)) {
    return (
      <div className="clu-switch-spaces">
        <button type="button" className="clu-switch-get" disabled={disabled || spaces === 'loading'} onClick={choose}>
          {spaces === 'loading' ? 'Reading spaces…' : 'Choose spaces…'}
        </button>
        {spaces === 'failed' ? (
          <p className="clu-switch-note clu-switch-error" role="alert">
            Rio couldn’t read the spaces in the other browser’s file.
          </p>
        ) : null}
      </div>
    )
  }
  if (spaces.length === 0) return <p className="clu-switch-note">The sidebar file has no spaces.</p>
  const nameOf = (p: ImportProfilePreview, i: number) => p.name.trim() || `Profile ${i + 1}`
  return (
    <>
      <fieldset ref={list} className="clu-switch-list clu-switch-spaces" disabled={disabled}>
        <legend className="clu-switch-legend">Spaces to bring</legend>
        <div className="clu-switch-cards">
          {spaces.map((s) => (
            <div key={s.key} className="clu-switch-card" data-off={left.has(s.key) || undefined}>
              <label className="clu-switch-item">
                <input type="checkbox" checked={!left.has(s.key)} onChange={(e) => toggle(s.key, e.currentTarget.checked)} />
                <span className="clu-switch-name">
                  {s.emoji ? `${s.emoji} ` : ''}
                  {s.name.trim() || 'Untitled space'}
                </span>
              </label>
              <SpacePreview space={s} profile={profiles.find((p) => p.key === s.profileKey)} items={items} />
              <span className="clu-switch-count">{`${s.pinned.toLocaleString('en-US')} pinned, ${s.today.toLocaleString('en-US')} Today`}</span>
            </div>
          ))}
        </div>
        {left.size >= spaces.length ? <p className="clu-switch-note">Tick at least one space.</p> : null}
      </fieldset>
      {profiles.length > 1 && (items.passwords || items.cookies) ? (
        <fieldset className="clu-switch-list clu-switch-spaces" disabled={disabled}>
          <legend className="clu-switch-legend">Passwords and sign-ins from</legend>
          {profiles.map((p, i) => (
            <label key={p.key} className="clu-switch-item">
              <input type="checkbox" checked={!locked.has(p.key)} onChange={(e) => toggleProfile(p.key, e.currentTarget.checked)} />
              <span>{nameOf(p, i)}</span>
            </label>
          ))}
        </fieldset>
      ) : null}
    </>
  )
}

/** The summary with counts, a second try at denied passwords, what was skipped, then each extension with its Reinstall button. */
export function SwitchSummary({ result, retry, busy = false }: {
  result: { value: SidebarImportResult | null; text: string; error: boolean }
  retry?: (() => void) | undefined
  busy?: boolean
}) {
  const extensions = result.value?.extensions ?? []
  const { rows, reinstall } = useReinstall()
  return (
    <div className="clu-switch-summary">
      <p className={result.error ? 'clu-switch-status clu-switch-error' : 'clu-switch-status'} role="status">
        {result.text}
      </p>
      {retry && result.value?.secretsDenied ? (
        <div>
          <button type="button" className="clu-switch-get" disabled={busy} onClick={retry}>
            Try passwords and sign-ins again
          </button>
        </div>
      ) : null}
      <SkippedList items={result.value?.skippedItems} />
      {extensions.length > 0 ? (
        <ul className="clu-switch-extensions" aria-label="Extensions to reinstall">
          {extensions.map((e) => {
            const row = rows[e.id] ?? 'idle'
            return (
              <li key={e.id}>
                <span>{e.name}</span>
                {row === 'installed' ? (
                  <span className="clu-switch-done">Installed</span>
                ) : (
                  <button type="button" className="clu-switch-get" disabled={row === 'installing'} onClick={() => void reinstall(e.id)}>
                    {row === 'installing' ? 'Installing…' : row === 'failed' ? 'Try again' : 'Reinstall'}
                  </button>
                )}
              </li>
            )
          })}
        </ul>
      ) : null}
    </div>
  )
}
