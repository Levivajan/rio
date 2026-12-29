// Import (the app settings' Advanced tab, and General at #import-chrome): pick a Chrome profile, what to bring over
// (bookmarks, history, open tabs, saved passwords and sign-ins) and the space it lands in, then Import; the same for
// any other browser's profile, for a file one exported, and for the browser that comes with macOS; or import the sidebar
// file from another browser (its profiles, spaces, pinned and Today tabs, favorites and history); or open Chromium's own password import from a CSV file. Detection
// runs when the section mounts and only checks what exists; progress comes from the `import` state field and the
// result shows inline (main also toasts it).
import { useEffect, useId, useRef, useState, type ReactNode } from 'react'
import { CHROME_CHANNEL_NAMES, importSummary, isSidebarResult, type ImportBrowser, type ImportDetect, type ImportResult } from '../../../shared/ipc/data'
import { IMPORT_BROWSER_NAMES, IMPORT_SIDEBAR_NAME, IMPORT_SYSTEM_NAME } from '../../../shared/import-names'
import type { CluState } from '../../../shared/state'
import { useCluState } from '../../common/useCluState'
import { clu } from '../../common/clu'
import { invoke } from '../../common/invoke'
import { Button, Card, Row, Select } from '../../common/controls'
import { ImportTiles, progressText, SkippedList, SwitchChecklist, SwitchReplaceAsk, SwitchSpaces, SwitchSummary, useSwitchImport } from '../../common/SwitchImport'

interface SpaceOption { id: string; name: string }

export function spaceOptions(s: CluState): SpaceOption[] {
  const order = new Map(s.spaceOrder.map((id, i) => [id, i]))
  return Object.values(s.spaces)
    .filter((sp) => sp && !sp.ephemeral && typeof sp.id === 'string')
    .sort((a, b) => (order.get(a.id) ?? Infinity) - (order.get(b.id) ?? Infinity) || a.id.localeCompare(b.id))
    .map((sp) => ({ id: sp.id, name: typeof sp.name === 'string' && sp.name.trim() ? sp.name : 'Untitled space' }))
}
const sameSpaces = (a: SpaceOption[], b: SpaceOption[]) => a.length === b.length && a.every((o, i) => o.id === b[i]?.id && o.name === b[i]?.name)

export { progressText }

/**
 * Keeps a finished import's result in view. The import adds profiles, which grows the sections above this one (their
 * profile pickers), and would push the result off screen.
 */
function useReveal<T extends HTMLElement>(shown: unknown) {
  const ref = useRef<T>(null)
  const profiles = useCluState((s) => Object.keys(s.profiles).length)
  useEffect(() => {
    if (shown) ref.current?.scrollIntoView?.({ block: 'nearest' })
  }, [shown, profiles])
  return ref
}

const START_ERRORS: Record<string, string> = {
  busy: 'An import is already running.',
  'private-space': 'Private spaces don’t keep imported data. Pick another space.'
}

/** import.detect once on mount: what it found, or 'failed'; null while it looks. */
function useImportDetect(): ImportDetect | 'failed' | null {
  const [found, setFound] = useState<ImportDetect | 'failed' | null>(null)
  useEffect(() => {
    let live = true
    void clu()
      .import.detect({})
      .catch(() => null)
      .then((r) => {
        if (live) setFound(r?.ok ? r.value : 'failed')
      })
    return () => {
      live = false
    }
  }, [])
  return found
}

function DetectFailed() {
  return (
    <Card>
      <Row label={<span className="clu-settings-error">Rio couldn’t look for other browsers.</span>} />
    </Card>
  )
}

export function ImportSection() {
  const found = useImportDetect()
  if (found === 'failed') return <DetectFailed />
  if (!found) return <Card aria-busy="true" />
  return (
    <>
      <ChromeImport found={found} />
      <OtherImport found={found} />
      <FileImport currentSpaceId={found.currentSpaceId} />
      {found.system === 'none' ? null : <SystemImport access={found.system} currentSpaceId={found.currentSpaceId} />}
      <SidebarImport found={found.arc.found} previous={found.arc.previous} />
      <PasswordImport />
    </>
  )
}

/** The command's and the section's name. */
export const IMPORT_CHROME = 'Import from Google Chrome'

/**
 * What Import from Google Chrome opens (the command bar, the File menu, onboarding's Import step load the
 * settings at #import-chrome): the Chrome import itself, first on the page and scrolled to. It brings the
 * saved passwords and sign-ins too; Chromium's own CSV import is the card under it.
 */
export function ChromeImportSection() {
  const found = useImportDetect()
  const box = useRef<HTMLElement>(null)
  useEffect(() => {
    if (found) box.current?.scrollIntoView?.({ block: 'start' })
  }, [found])
  return (
    <section ref={box} aria-label={IMPORT_CHROME} data-import-chrome="">
      <h2 className="clu-sw-heading">{IMPORT_CHROME}</h2>
      {found === 'failed' ? (
        <DetectFailed />
      ) : !found ? (
        <Card aria-busy="true" />
      ) : (
        <>
          <ChromeImport found={found} />
          <PasswordImport />
        </>
      )}
    </section>
  )
}

type Profile = ImportDetect['chrome']['profiles'][number]

/** Why no Chrome profile is offered, Chrome missing or Chrome there with nothing in it yet. */
export function noChromeText(installed: ImportDetect['chrome']['installed']): string {
  if (installed.length === 0) return 'Google Chrome isn’t installed on this Mac.'
  const names = new Intl.ListFormat('en', { type: 'conjunction' }).format(installed.map((c) => CHROME_CHANNEL_NAMES[c]))
  return `${names} ${installed.length > 1 ? 'are' : 'is'} installed, but no profile has bookmarks, history, passwords or other data to import yet.`
}

/** One profile the card can import, whichever browser it comes from. */
interface SourceProfile {
  key: string
  label: string
  dir: string
  hasBookmarks: boolean
  hasHistory: boolean
  hasTabs: boolean
  /** Whether its passwords can be read directly. */
  passwords: boolean
  /** Whether its browser keeps spaces Rio can bring; the row shows only then. */
  spaces?: boolean
  /** Whether it has addresses, permissions and a search engine the way Rio keeps them. */
  siteData: boolean
  request: { source: 'chrome'; channel: Profile['channel']; profileDir: string } | { source: 'browser'; browser: ImportBrowser; profileDir: string }
}

function ChromeImport({ found }: { found: ImportDetect }) {
  const profiles = found.chrome.profiles
  if (profiles.length === 0) {
    return (
      <Card role="group" aria-label="Google Chrome">
        <Row label="Google Chrome" hint={noChromeText(found.chrome.installed)} hintRole="status" />
      </Card>
    )
  }
  // Profiles from Beta, Dev or Canary (or from more than one channel) name their app.
  const named = profiles.some((p) => p.channel !== profiles[0]?.channel) || profiles[0]?.channel !== 'stable'
  return (
    <ProfileImport
      name="Google Chrome"
      label="Google Chrome profile"
      hint="Bookmarks become pinned tabs in an “Imported from Google Chrome” folder. Saved passwords and sign-ins need Google Chrome’s keychain key, which macOS asks you to allow. Google Chrome’s own files are only read."
      profiles={profiles.map((p) => ({
        key: `${p.channel}/${p.dir}`,
        label: named ? `${p.name} (${CHROME_CHANNEL_NAMES[p.channel]})` : p.name,
        dir: p.dir,
        hasBookmarks: p.hasBookmarks,
        hasHistory: p.hasHistory,
        hasTabs: true,
        passwords: true,
        siteData: true,
        request: { source: 'chrome', channel: p.channel, profileDir: p.dir }
      }))}
      currentSpaceId={found.currentSpaceId}
    />
  )
}

const lastUsed = (at: number) => new Intl.DateTimeFormat('en-US', { month: 'short', day: 'numeric', year: 'numeric' }).format(at)

/** The other browsers' profiles: each says which browser it is from, its own name and when that browser was last used. */
export function otherProfiles(sources: ImportDetect['sources']): SourceProfile[] {
  return sources.flatMap((b) =>
    b.profiles.map((p) => ({
      key: `${b.browser}/${p.dir}`,
      label: `${IMPORT_BROWSER_NAMES[b.browser]}, ${p.name}${b.lastUsedAt === null ? '' : ` (last used ${lastUsed(b.lastUsedAt)})`}`,
      dir: p.dir,
      hasBookmarks: p.hasBookmarks,
      hasHistory: p.hasHistory,
      hasTabs: p.hasTabs,
      passwords: p.hasPasswords ?? b.passwords,
      spaces: p.hasSpaces === true,
      siteData: b.siteData,
      request: { source: 'browser' as const, browser: b.browser, profileDir: p.dir }
    }))
  )
}

function OtherImport({ found }: { found: ImportDetect }) {
  const profiles = otherProfiles(found.sources)
  if (profiles.length === 0) return null
  return (
    <ProfileImport
      name="Another browser"
      label="Another browser’s profile"
      hint="Bookmarks become pinned tabs in an “Imported bookmarks” folder. Saved passwords and sign-ins may need the other browser’s keychain key, which macOS asks you to allow. Its own files are only read."
      profiles={profiles}
      currentSpaceId={found.currentSpaceId}
    />
  )
}

/** The space an import lands in: the one picked, else the window's, else the first. */
function useTargetSpace(currentSpaceId: string | null) {
  const [spaceId, setSpaceId] = useState<string | null>(null)
  const spaces = useCluState(spaceOptions, sameSpaces)
  const target = spaces.find((s) => s.id === spaceId) ?? spaces.find((s) => s.id === currentSpaceId) ?? spaces[0]
  return { spaces, target, setSpaceId }
}

function SpaceRow({ spaces, target, setSpaceId, disabled }: ReturnType<typeof useTargetSpace> & { disabled: boolean }) {
  const id = useId()
  return (
    <Row label="Into space" htmlFor={`${id}-space`}>
      <Select id={`${id}-space`} value={target?.id ?? ''} disabled={disabled || spaces.length === 0} onChange={(e) => setSpaceId(e.currentTarget.value)}>
        {spaces.map((s) => (
          <option key={s.id} value={s.id}>
            {s.name}
          </option>
        ))}
      </Select>
    </Row>
  )
}

type RunInput = Parameters<ReturnType<typeof clu>['import']['run']>[0]
interface Outcome { text: string; error: boolean; skipped?: ImportResult['skippedItems'] }

/** import.run for everything but the sidebar file: whether it runs, and what it brought or why it didn't start. */
function useImportRun() {
  const [running, setRunning] = useState(false)
  const [result, setResult] = useState<Outcome | null>(null)
  const run = async (input: RunInput) => {
    setRunning(true)
    setResult(null)
    // A call that rejects (its window went away) reads as an import that didn't start.
    const r = await clu()
      .import.run(input)
      .catch(() => null)
    if (r?.ok && !isSidebarResult(r.value)) setResult({ text: importSummary(r.value), error: r.value.error !== null, skipped: r.value.skippedItems })
    else {
      const reason = r && !r.ok ? (r.error.reason ?? '') : ''
      // The user closed the file panel: nothing to say.
      if (reason !== 'cancelled') setResult({ text: START_ERRORS[reason] ?? 'Rio couldn’t start the import.', error: true })
    }
    setRunning(false)
  }
  return { running, result, run }
}

/** The card's last row: progress or the result, what was skipped, and its buttons. */
function OutcomeRow({ running, result, children }: { running: boolean; result: Outcome | null; children: ReactNode }) {
  const progress = useCluState((s) => progressText(s.app.import))
  const status = useReveal<HTMLParagraphElement>(result)
  return (
    <>
      {running ? (
        <div className="clu-group-row">
          <ImportTiles />
        </div>
      ) : null}
      <div className="clu-group-row">
        <p ref={status} className={result?.error ? 'clu-settings-status clu-settings-error' : 'clu-settings-status'} role="status">
          {running ? (progress ?? 'Starting…') : (result?.text ?? '')}
        </p>
        {children}
      </div>
      {!running && result?.skipped && result.skipped.length > 0 ? (
        <div className="clu-group-row">
          <SkippedList items={result.skipped} />
        </div>
      ) : null}
    </>
  )
}

const WANTED = { bookmarks: true, history: true, tabs: true, spaces: true, passwords: true, cookies: true, autofill: true, searchEngine: true }

function ProfileImport({ name, label, hint, profiles, currentSpaceId }: {
  name: string
  label: string
  hint: string
  profiles: SourceProfile[]
  currentSpaceId: string | null
}) {
  const [picked, setPicked] = useState<string | null>(null)
  const [want, setWant] = useState(WANTED)
  const space = useTargetSpace(currentSpaceId)
  const { running, result, run } = useImportRun()
  const id = useId()

  const profile = profiles.find((p) => p.key === picked) ?? profiles[0]
  const dupNames = new Set(profiles.map((p) => p.label).filter((n, i, all) => all.indexOf(n) !== i))
  const rows: { id: keyof typeof WANTED; label: string; can: boolean }[] = [
    { id: 'bookmarks', label: 'Bookmarks', can: !!profile?.hasBookmarks },
    { id: 'history', label: 'History (last 90 days)', can: !!profile?.hasHistory },
    { id: 'tabs', label: 'Open tabs, as Today tabs', can: !!profile?.hasTabs },
    ...(profile?.spaces ? [{ id: 'spaces' as const, label: 'Its spaces, with their pinned tabs and folders', can: true }] : []),
    { id: 'passwords', label: 'Saved passwords', can: !!profile?.passwords },
    { id: 'cookies', label: 'Sign-ins (cookies, site storage, permissions), so sites stay signed in', can: true },
    { id: 'autofill', label: 'Saved addresses', can: !!profile?.siteData },
    { id: 'searchEngine', label: 'Default search engine', can: !!profile?.siteData }
  ]
  const items = Object.fromEntries(rows.map((r) => [r.id, r.can && want[r.id]])) as typeof WANTED
  const { target } = space
  const canRun = !!profile && !!target && Object.values(items).some(Boolean) && !running

  return (
    <Card role="group" aria-label={name}>
      <Row label={label} htmlFor={`${id}-profile`} hint={hint} hintId={`${id}-profile-hint`}>
        <Select
          id={`${id}-profile`}
          value={profile?.key ?? ''}
          aria-describedby={`${id}-profile-hint`}
          disabled={running}
          onChange={(e) => setPicked(e.currentTarget.value)}
        >
          {profiles.map((p) => (
            <option key={p.key} value={p.key}>
              {dupNames.has(p.label) ? `${p.label} (${p.dir})` : p.label}
            </option>
          ))}
        </Select>
      </Row>
      <fieldset className="clu-group-row" disabled={running}>
        <legend className="clu-group-row-label">What to import</legend>
        <div className="clu-settings-checks">
          {rows.map((r) => (
            <label key={r.id} className="clu-settings-check">
              <input
                type="checkbox"
                checked={items[r.id]}
                disabled={!r.can}
                onChange={(e) => {
                  const on = e.currentTarget.checked
                  setWant((was) => ({ ...was, [r.id]: on }))
                }}
              />
              <span>{r.label}</span>
            </label>
          ))}
          {profile && !profile.passwords ? (
            <p className="clu-switch-note">This profile’s passwords come over from a CSV file its browser exports: use Import passwords from a CSV file below.</p>
          ) : null}
        </div>
      </fieldset>
      <SpaceRow {...space} disabled={running} />
      <OutcomeRow running={running} result={result}>
        <Button
          variant="primary"
          disabled={!canRun}
          onClick={() => {
            if (profile && target) void run({ ...profile.request, ...items, targetSpaceId: target.id })
          }}
        >
          {running ? 'Importing…' : 'Import'}
        </Button>
      </OutcomeRow>
    </Card>
  )
}

/** A bookmarks file or an export folder: the browser process asks for it in its own open panel. */
function FileImport({ currentSpaceId }: { currentSpaceId: string | null }) {
  const space = useTargetSpace(currentSpaceId)
  const { running, result, run } = useImportRun()
  const { target } = space
  const start = (folder: boolean) => {
    if (target) void run({ source: 'file', folder, targetSpaceId: target.id })
  }
  return (
    <Card role="group" aria-label="Exported file">
      <Row
        label="A file another browser exported"
        hint="A bookmarks .html file, or an export .zip or its folder. Bookmarks become pinned tabs in an “Imported bookmarks” folder; history and passwords in the export come too."
      />
      <SpaceRow {...space} disabled={running} />
      <OutcomeRow running={running} result={result}>
        <Button disabled={running || !target} onClick={() => start(true)}>
          Choose folder…
        </Button>
        <Button disabled={running || !target} onClick={() => start(false)}>
          Choose file…
        </Button>
      </OutcomeRow>
    </Card>
  )
}

/** The browser that comes with macOS, by its name: readable only with Full Disk Access, which the user gives in System Settings. */
function SystemImport({ access, currentSpaceId }: { access: 'readable' | 'denied'; currentSpaceId: string | null }) {
  const space = useTargetSpace(currentSpaceId)
  const { running, result, run } = useImportRun()
  const [failed, setFailed] = useState(false)
  const { target } = space
  if (access === 'denied') {
    return (
      <Card role="group" aria-label={IMPORT_SYSTEM_NAME}>
        <Row
          label={IMPORT_SYSTEM_NAME}
          hint={
            failed ? (
              <span className="clu-settings-error">System Settings didn’t open. Full Disk Access is under Privacy & Security.</span>
            ) : (
              'macOS keeps its bookmarks and history private. Turn on Rio under Full Disk Access and reopen Rio, or export a file from it and choose the file above.'
            )
          }
          hintRole={failed ? 'status' : undefined}
        >
          <Button onClick={() => void invoke(clu().import.openDiskAccess()).then((r) => setFailed(!r.ok))}>Open System Settings</Button>
        </Row>
      </Card>
    )
  }
  return (
    <Card role="group" aria-label={IMPORT_SYSTEM_NAME}>
      <Row label={IMPORT_SYSTEM_NAME} hint="Bookmarks become pinned tabs in an “Imported bookmarks” folder; history from the last 90 days comes too. Its passwords come over from a CSV file it exports." />
      <SpaceRow {...space} disabled={running} />
      <OutcomeRow running={running} result={result}>
        <Button
          variant="primary"
          disabled={running || !target}
          onClick={() => {
            if (target) void run({ source: 'system', targetSpaceId: target.id })
          }}
        >
          {running ? 'Importing…' : 'Import'}
        </Button>
      </OutcomeRow>
    </Card>
  )
}

/**
 * The sidebar file from the browser that keeps one: what comes over, one button; the files are only read, and the result says what
 * isn't brought over. Passwords and sign-ins (cookies) need the other browser's keychain key, which macOS asks the user
 * to allow.
 */
function SidebarImport({ found, previous = 0, title = `Sidebar file from ${IMPORT_SIDEBAR_NAME}` }: { found: boolean; previous?: number; title?: string }) {
  const { items, toggle, running, progress, result, run, replacing, question, replace, keep, choice, noSpace, retrySecrets, wantsSecrets } = useSwitchImport(previous)
  const id = useId()
  const outcome = useReveal<HTMLDivElement>(result)
  // The question sits under the button and is scrolled to, so Cancel and Replace show without scrolling.
  const ask = useReveal<HTMLDivElement>(replacing)

  return (
    <Card role="group" aria-labelledby={`${id}-title`} data-switch-import="">
      <Row
        label={title}
        labelId={`${id}-title`}
        hint={
          found
            ? 'Adds a profile for each profile in the file, with what you tick below. The other browser’s files are only read.'
            : `No sidebar file from ${IMPORT_SIDEBAR_NAME} was found on this Mac.`
        }
        hintRole={found ? undefined : 'status'}
      >
        {found ? (
          <Button disabled={running || replacing !== null || noSpace} onClick={() => void run()}>
            {running ? 'Importing…' : 'Bring everything over'}
          </Button>
        ) : null}
      </Row>
      {found && replacing !== null ? (
        <div ref={ask} className="clu-group-row">
          <SwitchReplaceAsk previous={replacing} question={question} replace={replace} keep={keep} secrets={wantsSecrets ? () => void retrySecrets() : undefined} />
        </div>
      ) : null}
      {found ? (
        <div className="clu-group-row">
          <div>
            <SwitchChecklist items={items} toggle={toggle} disabled={running} />
            <SwitchSpaces choice={choice} disabled={running} />
          </div>
        </div>
      ) : null}
      {found && running ? (
        <div ref={outcome} className="clu-group-row">
          <p className="clu-settings-status" role="status">
            {progress ?? 'Starting…'}
          </p>
          <ImportTiles />
        </div>
      ) : null}
      {found && !running && result ? (
        <div ref={outcome} className="clu-group-row">
          <SwitchSummary result={result} retry={wantsSecrets ? () => void retrySecrets() : undefined} />
        </div>
      ) : null}
    </Card>
  )
}

/** The command's and the card's name. */
export const IMPORT_ARC = 'Import from Arc'

/**
 * For a Rio past its first run: Settings, General, one row that opens the first run's switch in place (the
 * checklist, "Bring everything over", progress, the summary with counts). `open` opens it from outside (the command
 * bar's Import from Arc loads the settings at #import-arc). Collapsed, the pane keeps its two short cards' height.
 */
export function ArcImport({ open: opened }: { open: boolean }) {
  const [open, setOpen] = useState(opened)
  const [found, setFound] = useState<boolean | null>(null)
  const [previous, setPrevious] = useState(0)
  const box = useRef<HTMLDivElement>(null)

  useEffect(() => {
    if (opened) setOpen(true)
  }, [opened])
  useEffect(() => {
    if (!open) return
    let live = true
    void clu()
      .import.detect({})
      .catch(() => null)
      .then((r) => {
        if (!live) return
        setFound(r?.ok === true && r.value.arc.found)
        setPrevious(r?.ok ? r.value.arc.previous : 0)
      })
    return () => {
      live = false
    }
  }, [open])
  useEffect(() => {
    if (open && found !== null) box.current?.scrollIntoView?.({ block: 'nearest' })
  }, [open, found])

  if (open && found !== null) {
    return (
      <div ref={box}>
        <SidebarImport found={found} previous={previous} title={IMPORT_ARC} />
      </div>
    )
  }
  return (
    <Card role="group" aria-label={IMPORT_ARC}>
      <Row label={IMPORT_ARC} hint="Spaces, pinned tabs, favorites, passwords and sign-ins. The other browser’s files are only read.">
        <Button disabled={open} onClick={() => setOpen(true)}>
          {open ? 'Looking…' : 'Import…'}
        </Button>
      </Row>
    </Card>
  )
}

/** Chromium's own password import from a CSV file: its page opens in this window's space and asks for the file. */
function PasswordImport() {
  const [state, setState] = useState<'idle' | 'opening' | 'failed'>('idle')
  const id = useId()

  const open = async () => {
    setState('opening')
    const r = await invoke(clu().import.openPasswords())
    setState(r.ok ? 'idle' : 'failed')
  }

  return (
    <Card role="group" aria-labelledby={`${id}-title`}>
      <Row
        label="Import passwords from a CSV file"
        labelId={`${id}-title`}
        hint={state === 'failed' ? <span className="clu-settings-error">The password import didn’t open.</span> : undefined}
        hintRole={state === 'failed' ? 'status' : undefined}
      >
        <Button disabled={state === 'opening'} onClick={() => void open()}>
          {state === 'opening' ? 'Opening…' : 'Import'}
        </Button>
      </Row>
    </Card>
  )
}
