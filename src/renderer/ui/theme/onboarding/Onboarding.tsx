// First-run onboarding: a full-window takeover in
// the UI webContents while app.onboarding.show is set. No page view is attached; the frame behind it is inert and the
// traffic lights stay visible. Steps: welcome, look, moves, default browser, import, done; each has Back and
// "Skip setup". "Start browsing" opens the command bar in new-tab mode; "Skip setup" leaves the empty state.
import { useEffect, useLayoutEffect, useRef, useState, type CSSProperties, type ReactNode, type RefObject } from 'react'
import iconUrl from '../../../../../assets/brand/clu-icon.svg'
import { invoke } from '../../../common/invoke'
import { useOpenAtLogin } from '../../../common/useOpenAtLogin'
import { useCluState, useWindowId } from '../../../common/useCluState'
import { useReducedMotion } from '../../../common/useReducedMotion'
import type { ResolvedMode } from '../../../../shared/theme/appearance'
import type { SpaceTheme } from '../../../../shared/theme/types'
import type { SpaceColor } from '../../../../shared/types'
import { grainTileUrl } from '../grain'
import { spaceLook } from '../layer'
import '../theme.css'
import { ThemeEditor } from '../../../overlay/theme/ThemePicker'
import { defaultBrowserOutcome, isSidebarChord, lookZoom, nextStep, prevStep, stepsFor, type Step } from './steps'
import './onboarding.css'
import { clu } from '../../../common/clu'
import { Button } from '../../../common/controls'
import { IMPORT_BROWSER_NAMES, IMPORT_SIDEBAR_NAME, IMPORT_SYSTEM_NAME } from '../../../../shared/import-names'
import { nothingCame } from '../../../../shared/import-summary'
import { ImportTiles, SwitchChecklist, SwitchReplaceAsk, SwitchSpaces, SwitchSummary, useSwitchImport } from '../../../common/SwitchImport'

type HeadingRef = RefObject<HTMLHeadingElement | null>

/** How long the moves step shows the sidebar preview toggling before it moves on. */
const TOGGLE_HOLD_MS = 600
/** What the look step's card keeps beside the editor: its 16 pt padding each side, the 20 pt gap, a 160 pt title column. */
const LOOK_SIDE = 16 * 2 + 20 + 160

/**
 * What detection saw, so the Import step offers only what it can bring. `names`: the browsers it found besides the one
 * with the sidebar file, as the import calls them.
 */
interface Found { switch: boolean; chrome: boolean; other: boolean; names: string[] }
const listed = (names: string[]) => new Intl.ListFormat('en', { type: 'conjunction' }).format(names)

export function Onboarding() {
  const show = useCluState((s) => s.app.onboarding.show)
  return show ? <Takeover /> : null
}

function Takeover() {
  const [step, setStep] = useState<Step>('welcome')
  // When another browser's sidebar file is on this Mac, setup opens on the switch screen first.
  const [switching, setSwitching] = useState(false)
  // Once the switch screen showed, imported or declined, the Import step does not ask again.
  const [switched, setSwitched] = useState(false)
  const [previous, setPrevious] = useState(0)
  const [found, setFound] = useState<Found>({ switch: false, chrome: false, other: false, names: [] })
  // The switch lives here, not on its screen: Not now leaves an import running, and the last step says how it ended.
  const flow = useSwitchImport(previous)
  const [seen, setSeen] = useState(false)
  // Detection can answer after the user moved on; the switch screen only ever opens on the welcome step.
  const at = useRef<Step>('welcome')
  useEffect(() => {
    let live = true
    // Only whether the folders are there: macOS warns about an app that reads in them before the user asked for it.
    void clu()
      .import.detect({ quick: true })
      .catch(() => null)
      .then((r) => {
        if (!live || !r?.ok) return
        const { arc, seen } = r.value
        const names = (seen?.browsers ?? []).map((b) => IMPORT_BROWSER_NAMES[b]).filter(Boolean)
        if (seen?.chrome) names.unshift('Google Chrome')
        if (seen?.system) names.push(IMPORT_SYSTEM_NAME)
        setFound({ switch: arc.found, chrome: seen?.chrome === true, other: seen?.other === true, names })
        if (!arc.found) return
        setPrevious(arc.previous)
        if (at.current === 'welcome') setSwitching(true)
      })
    return () => {
      live = false
    }
  }, [])
  const [toggled, setToggled] = useState(false)
  const reduced = useReducedMotion()
  const resolved = useCluState((s) => s.app.appearance.resolved)
  // The look edits the space this window shows (the sidebar behind the takeover), the first one only when
  // the window has none yet.
  const windowId = useWindowId()
  // After an import it is the space the other browser's first space became, where the window goes when setup ends.
  const imported = flow.result?.value?.mainSpaceId ?? null
  const spaceId = useCluState((s) => {
    if (imported && s.spaces[imported]) return imported
    const active = windowId ? s.windows[windowId]?.activeSpaceId : undefined
    return active && s.spaces[active] ? active : (s.spaceOrder[0] ?? null)
  })
  const theme = useCluState((s) => (spaceId ? (s.spaces[spaceId]?.theme ?? null) : null))
  const color = useCluState((s) => (spaceId ? (s.spaces[spaceId]?.color ?? 'blue') : 'blue'))
  const heading = useRef<HTMLHeadingElement>(null)

  const go = (s: Step) => {
    setToggled(false)
    at.current = s
    setStep(s)
  }

  // The sidebar and page card behind the takeover take no pointer, focus or screen reader input.
  useEffect(() => {
    const frame = document.querySelector('.clu-frame')
    frame?.setAttribute('inert', '')
    return () => frame?.removeAttribute('inert')
  }, [])

  useEffect(() => heading.current?.focus(), [step, switching])

  // Cmd+S never toggles the hidden sidebar from here; on the moves step it plays the preview and moves on.
  useEffect(() => {
    let timer: ReturnType<typeof setTimeout> | null = null
    const onKey = (e: KeyboardEvent) => {
      if (!isSidebarChord(e)) return
      e.preventDefault()
      if (step !== 'moves' || timer) return
      setToggled(true)
      timer = setTimeout(() => go(nextStep('moves')), reduced ? 0 : TOGGLE_HOLD_MS)
    }
    window.addEventListener('keydown', onKey, true)
    return () => {
      window.removeEventListener('keydown', onKey, true)
      if (timer) clearTimeout(timer)
    }
  }, [step, reduced])

  const skip = () => void clu().onboarding.complete({ skipped: true })
  const steps = stepsFor(switched)
  const next = () => go(nextStep(step, switched))
  const back = step === 'welcome' ? undefined : () => go(prevStep(step, switched))

  return (
    <div className="clu-ob" data-step={step} role="dialog" aria-modal="true" aria-labelledby="clu-ob-title">
      <Backdrop theme={theme} color={color} resolved={resolved} />
      <div className="clu-ob-top">
        {step === 'done' ? null : (
          <Button className="clu-ob-link" onClick={skip}>
            Skip setup
          </Button>
        )}
      </div>
      <div className="clu-ob-center">
        <section className="clu-ob-card">
          {switching ? (
            <Switch
              heading={heading}
              flow={flow}
              next={(done) => {
                setSeen(flow.result !== null)
                setSwitching(false)
                setSwitched(done)
              }}
            />
          ) : step === 'welcome' ? (
            <Panel heading={heading} title="Welcome to Rio" icon actions={<Primary onClick={next}>Get started</Primary>}>
              <p>Your tabs live in the sidebar, and everything else is one keystroke away.</p>
            </Panel>
          ) : step === 'look' ? (
            <Panel heading={heading} title="Pick a look" back={back} actions={<Primary onClick={next}>Continue</Primary>}>
              <Look spaceId={spaceId} />
            </Panel>
          ) : step === 'moves' ? (
            <Panel heading={heading} title="Three moves to know" back={back} actions={<Primary onClick={next}>Continue</Primary>}>
              <Moves toggled={toggled} />
            </Panel>
          ) : step === 'default-browser' ? (
            <DefaultBrowser heading={heading} back={back} next={next} />
          ) : step === 'import' ? (
            <Import heading={heading} back={back} next={next} found={found} />
          ) : (
            <Panel heading={heading} title="You're all set" back={back} actions={<Primary onClick={() => void start(imported !== null)}>Start browsing</Primary>}>
              <p>Type a site or a search in the command bar. Press ⌘T whenever you want a new page.</p>
              {seen ? null : flow.running ? (
                <p className="clu-ob-note" role="status">
                  {flow.progress ?? 'Your import is still running…'}
                </p>
              ) : flow.result ? (
                <SwitchSummary result={flow.result} />
              ) : null}
              {switched && (found.chrome || found.other) ? (
                <p className="clu-ob-note">You can bring more over from {found.names.length > 0 ? listed(found.names) : 'other browsers'} at any time: Settings, Advanced, Import.</p>
              ) : null}
            </Panel>
          )}
        </section>
        <ol className="clu-ob-dots" aria-label={`Step ${steps.indexOf(step) + 1} of ${steps.length}`}>
          {steps.map((s) => (
            <li key={s} data-current={s === step} />
          ))}
        </ol>
      </div>
    </div>
  )
}

/**
 * The takeover's backdrop is the space itself as the frame draws it: the same stops, the corner layout for three
 * colors and the grain tile at the window's opacity, so the editor's color and grain show together, at once, in light
 * and dark. A space with no theme row draws the legacy look the sidebar shows, so the first edit moves nothing else.
 */
function Backdrop({ theme, color, resolved }: { theme: SpaceTheme | null; color: SpaceColor; resolved: ResolvedMode }) {
  const look = spaceLook({ theme, color }, resolved)
  const tile = grainTileUrl(theme?.noise)
  const style = { '--clu-theme-c0': look.stops[0], '--clu-theme-c1': look.stops[1], '--clu-theme-c2': look.stops[2] } as CSSProperties
  return (
    <div className="clu-theme-bg clu-ob-bg" aria-hidden="true" data-colors={look.colors || undefined} style={style}>
      {tile ? <div className="clu-theme-grain" style={{ backgroundImage: `url(${tile})`, opacity: look.grainOpacity }} /> : null}
    </div>
  )
}

/**
 * "Start browsing": hide onboarding, make sure the sidebar shows, then the command bar in new-tab mode. After an import
 * the browser moves on to the imported space, maybe in another window, and opens the command bar there: this one is
 * closing, so it asks for nothing more.
 */
async function start(imported: boolean): Promise<void> {
  await clu().onboarding.complete({ skipped: false })
  if (imported) return
  const r = await clu().state.get()
  const windowId = clu().windowId
  const w = r.ok && windowId ? r.value.windows[windowId] : undefined
  if (w?.shell.sidebar.hidden && !w.shell.focusMode) await clu().commands.run({ id: 'sidebar.toggle' })
  await clu().commands.run({ id: 'commandbar.newTab' })
}

function Panel(props: {
  heading: HeadingRef
  title: string
  icon?: boolean
  back?: () => void
  actions: ReactNode
  children: ReactNode
}) {
  return (
    <>
      {props.icon ? <img className="clu-ob-icon" src={iconUrl} alt="" width={72} height={72} /> : null}
      <h1 id="clu-ob-title" ref={props.heading} tabIndex={-1}>
        {props.title}
      </h1>
      <div className="clu-ob-body">{props.children}</div>
      <div className="clu-ob-actions">
        {props.back ? (
          <Button onClick={props.back}>Back</Button>
        ) : (
          <span />
        )}
        <div className="clu-ob-actions-end">{props.actions}</div>
      </div>
    </>
  )
}

function Primary({ onClick, children }: { onClick: () => void; children: ReactNode }) {
  return (
    <Button variant="primary" onClick={onClick}>
      {children}
    </Button>
  )
}

function Secondary({ onClick, children }: { onClick: () => void; children: ReactNode }) {
  return (
    <Button onClick={onClick}>{children}</Button>
  )
}

/** The space theme editor itself, the same one the space menu opens: the color canvas with − and +, every swatch
 * page, intensity, grain and the mode buttons, on the window's space, scaled down to fit the card at the smallest window. */
function Look({ spaceId }: { spaceId: string | null }) {
  const windowId = useWindowId()
  const slot = useRef<HTMLDivElement>(null)
  const [zoom, setZoom] = useState(1)
  useLayoutEffect(() => {
    const el = slot.current
    if (!el) return
    // The height is the slot's (the card's); the width is what the card leaves beside the title column, since the
    // slot's own width follows the zoom.
    const card = el.closest<HTMLElement>('.clu-ob-card')
    const fit = () => setZoom(lookZoom(card ? card.clientWidth - LOOK_SIDE : el.clientWidth, el.clientHeight))
    fit()
    if (typeof ResizeObserver === 'undefined') return
    const ro = new ResizeObserver(fit)
    ro.observe(el)
    if (card) ro.observe(card)
    return () => ro.disconnect()
  }, [])
  return (
    <div ref={slot} className="clu-ob-look" style={{ '--clu-ob-look-zoom': zoom } as CSSProperties}>
      {spaceId ? <ThemeEditor spaceId={spaceId} windowId={windowId ?? ''} inline /> : null}
    </div>
  )
}

function Keys({ keys, label }: { keys: string[]; label: string }) {
  return (
    <span className="clu-ob-keys" aria-label={label} role="img">
      {keys.map((k) => (
        <kbd key={k}>{k}</kbd>
      ))}
    </span>
  )
}

function Moves({ toggled }: { toggled: boolean }) {
  return (
    <>
      <ul className="clu-ob-moves">
        <li>
          <Keys keys={['⌘', 'T']} label="Command T" />
          <span>Open a site, search or run a command from the command bar.</span>
        </li>
        <li data-try="true">
          <Keys keys={['⌘', 'S']} label="Command S" />
          <span>Show or hide the sidebar.</span>
          <span className="clu-ob-mini" data-toggled={toggled} aria-hidden="true">
            <span className="clu-ob-mini-sidebar" />
            <span className="clu-ob-mini-page" />
          </span>
        </li>
        <li>
          <Keys keys={['⇧', '⌘', 'C']} label="Shift Command C" />
          <span>Copy the link of the page you are on.</span>
        </li>
      </ul>
      <p className="clu-ob-hint" role="status">
        {toggled ? 'Press ⌘S again any time to bring it back.' : 'Press ⌘S to try it.'}
      </p>
    </>
  )
}

/** Open Rio at login, off until the user ticks it; nothing in a build macOS can't open at login. */
function AtLogin() {
  const { status, note, busy, set } = useOpenAtLogin()
  if (status === 'unavailable') return null
  return (
    <div>
      <label className="clu-switch-item clu-ob-login">
        <input type="checkbox" checked={status === 'on'} disabled={busy} onChange={(e) => void set(e.currentTarget.checked)} />
        <span>Open Rio at login</span>
      </label>
      {note ? (
        <p className="clu-ob-note" role="status">
          {note}
        </p>
      ) : null}
    </div>
  )
}

function DefaultBrowser({ heading, back, next }: { heading: HeadingRef; back?: () => void; next: () => void }) {
  const isDefault = useCluState((s) => s.app.defaultBrowser === 'default')
  const [unavailable, setUnavailable] = useState(false)
  const [busy, setBusy] = useState(false)
  const request = async () => {
    setBusy(true)
    const outcome = defaultBrowserOutcome(await invoke(clu().platform.requestDefaultBrowser()))
    setBusy(false)
    if (outcome === 'advance') next()
    else setUnavailable(true)
  }
  if (isDefault) {
    return (
      <Panel heading={heading} title="Rio is your default browser" back={back} actions={<Primary onClick={next}>Continue</Primary>}>
        <p>Links you open in other apps already come here.</p>
        <AtLogin />
      </Panel>
    )
  }
  return (
    <Panel
      heading={heading}
      title="Make Rio your default browser"
      back={back}
      actions={
        unavailable ? (
          <Primary onClick={next}>Skip</Primary>
        ) : (
          <>
            <Secondary onClick={next}>Skip</Secondary>
            <Button variant="primary" disabled={busy} onClick={() => void request()}>
              Set as default browser
            </Button>
          </>
        )
      }
    >
      <p>Links you click in Mail, Messages and other apps then open in a Mini window, so you can read them and get back to work.</p>
      <AtLogin />
      {unavailable ? (
        <p className="clu-ob-note" role="status">
          Install Rio in Applications to make it your default browser.
        </p>
      ) : null}
    </Panel>
  )
}

/**
 * The switch screen: everything another browser holds, one checkbox each, one button, then progress and the
 * summary. Not now moves on from every step; an import already running finishes on its own, and finishing setup moves
 * the window to the imported main space.
 */
/** `next(done)`: done is true after an import that worked or a Not now, false after one that failed. */
function Switch({ heading, flow, next }: { heading: HeadingRef; flow: ReturnType<typeof useSwitchImport>; next: (done: boolean) => void }) {
  const { items, toggle, running, progress, result, run, replacing, question, replace, keep, choice, noSpace, retrySecrets, wantsSecrets } = flow
  const secrets = wantsSecrets ? () => void retrySecrets() : undefined
  const actions = result && !running ? (
    // An empty sidebar file brought nothing, so the Import step still has something to offer.
    <Primary onClick={() => next(!result.error && result.value !== null && !nothingCame(result.value))}>Continue</Primary>
  ) : (
    <>
      <Button onClick={() => next(true)}>Not now</Button>
      <Button variant="primary" disabled={running || replacing !== null || noSpace} onClick={() => void run()}>
        {running ? 'Bringing it over…' : 'Bring everything over'}
      </Button>
    </>
  )
  return (
    <Panel heading={heading} title="Bring everything over" icon actions={actions}>
      <p>Rio found {IMPORT_SIDEBAR_NAME} on this Mac. Bring your spaces, tabs and sign-ins over in one go; its files are only read.</p>
      {result && !running ? (
        <SwitchSummary result={result} retry={secrets} />
      ) : replacing !== null ? (
        <SwitchReplaceAsk previous={replacing} question={question} replace={replace} keep={keep} secrets={secrets} />
      ) : running ? (
        <>
          <p className="clu-ob-note" role="status">
            {progress ?? 'Starting…'}
          </p>
          <ImportTiles />
        </>
      ) : (
        <>
          <SwitchChecklist items={items} toggle={toggle} disabled={running} />
          <SwitchSpaces choice={choice} disabled={running} />
        </>
      )}
    </Panel>
  )
}

function Import({ heading, back, next, found }: { heading: HeadingRef; back?: () => void; next: () => void; found: Found }) {
  const names = found.switch ? [IMPORT_SIDEBAR_NAME, ...found.names] : found.names
  const [failed, setFailed] = useState(false)
  const finish = async (opened: Promise<{ ok: boolean }>) => {
    if ((await opened).ok) await clu().onboarding.complete({ skipped: false })
    else setFailed(true)
  }
  // Each source opens its own import (never General alone): the Chrome import (#import-chrome) picks the
  // profile and what to bring, the Import from Arc card the sidebar file, Chromium's password page the CSV file;
  // opening one ends setup.
  const command = (id: 'settings.importChrome' | 'settings.importArc') => finish(invoke(clu().commands.run({ id })))
  // Advanced holds every other source: another browser's profile, an exported file, the browser that comes with macOS.
  const advanced = () => finish(invoke(clu().settings.open({ section: 'advanced' })))
  const passwords = () => finish(invoke(clu().import.openPasswords()))
  return (
    <Panel heading={heading} title="Bring everything over" back={back} actions={<Primary onClick={next}>Skip</Primary>}>
      <p>
        {found.switch || found.chrome || found.other
          ? `${names.length > 0 ? `Rio found ${listed(names)} on this Mac.` : 'Switching browsers?'} Bring your bookmarks, history, open tabs, saved passwords and sign-ins over. The files are only read.`
          : 'Rio found no other browser on this Mac. You can still bring over a file you exported from one.'}
      </p>
      <div className="clu-ob-sources">
        {found.switch ? <Button onClick={() => void command('settings.importArc')}>Bring over spaces and tabs</Button> : null}
        {found.chrome ? <Button onClick={() => void command('settings.importChrome')}>From Google Chrome</Button> : null}
        <Button onClick={() => void advanced()}>{found.other ? 'From another browser or a file' : 'From an exported file'}</Button>
        <Button onClick={() => void passwords()}>Import passwords from a CSV file</Button>
      </div>
      {failed ? (
        <p className="clu-ob-note" role="status">
          That did not open. You can import any time from Settings.
        </p>
      ) : null}
    </Panel>
  )
}
