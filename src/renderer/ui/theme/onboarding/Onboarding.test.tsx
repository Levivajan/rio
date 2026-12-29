// First run with another browser's sidebar file on the Mac: setup opens on the switch screen, which sends
// the ticked items, shows the summary, and moves on to the welcome step; without the file it opens on welcome.
import { act, cleanup, fireEvent, render, screen, within } from '@testing-library/react'
import { describe, expect, it, vi } from 'vitest'
import type { IpcResult } from '../../../../shared/ipc'
import { IMPORT_SIDEBAR_NAME } from '../../../../shared/import-names'
import type { ImportDetect, SidebarImportResult } from '../../../../shared/ipc/data'
import { defaultSpaceState, defaultState, defaultWindowState, type CluState } from '../../../../shared/state'
import type { OpenAtLogin } from '../../../../shared/state/platform'
import { stubClu } from '../../../../test-utils/stubClu'
import { clu } from '../../../common/clu'
import { ALL_ITEMS } from '../../../common/SwitchImport'
import { Onboarding } from './Onboarding'
import { SWATCH_PAGES } from '../../../../shared/theme/picker'
import type { SpaceTheme } from '../../../../shared/theme/types'
import { defaultThemeFor, rgbToHex, themeStops } from '../../../../shared/theme/space'
import { grainAlpha } from '../grain'

// jsdom has no 2D canvas: the grain tile is a fixed data URL here, so the backdrop and the swatches draw it.
const TILE = 'data:image/png;base64,AAAA'
vi.mock('../grain', async (load) => ({ ...(await load<typeof import('../grain')>()), grainTileUrl: () => TILE }))

const RESULT: SidebarImportResult = {
  profiles: 1,
  spaces: 2,
  pinned: 4,
  today: 1,
  favorites: 2,
  history: 3,
  bookmarks: 2,
  searchEngine: null,
  extensions: [{ id: 'b'.repeat(32), name: 'Reader' }],
  passwords: 0,
  cookies: 0,
  secretsDenied: true,
  secretsSkipped: 0,
  skipped: { unsupported: 0, missing: 0, cycles: 0, badUrls: 0, overCap: 0, duplicates: 0, historyFiles: 0 },
  error: null
}

async function setup(found: boolean, previous = 0, over: Partial<CluState> = {}, more: Partial<ImportDetect> = {}) {
  const stub = stubClu()
  const runs: unknown[] = []
  const created: unknown[] = []
  const installs: IpcResult<null>[] = []
  let finish: (r: IpcResult<SidebarImportResult>) => void = () => undefined
  const area = stub.clu.import as unknown as Record<string, (p: unknown) => Promise<unknown>>
  const detect: ImportDetect = { chrome: { installed: [], profiles: [] }, arc: { found, previous }, sources: [], system: 'none', currentSpaceId: null, ...more }
  const looks: unknown[] = []
  area.detect = async (p) => {
    looks.push(p)
    return { ok: true, value: detect }
  }
  area.run = (p) => {
    runs.push(p)
    return new Promise((res) => (finish = res))
  }
  // Reinstall asks the browser for the store's install prompt; `installs` answers each click in turn.
  ;(stub.clu.extensions as unknown as Record<string, (p: unknown) => Promise<unknown>>).installFromStore = (p) => {
    created.push(p)
    return Promise.resolve(installs.shift() ?? { ok: true, value: null })
  }
  window.clu = stub.clu
  const state: CluState = { ...defaultState(), rev: 1, app: { ...defaultState().app, onboarding: { show: true } }, ...over }
  render(<Onboarding />)
  act(() => stub.push({ kind: 'snapshot', rev: 1, state }))
  await act(async () => undefined)
  return { calls: stub.calls, push: stub.push, runs, looks, state, created, installs, finish: (r: IpcResult<SidebarImportResult>) => act(async () => finish(r)) }
}

describe('Onboarding, switch from another browser', () => {
  it('opens on the switch screen, brings the ticked items over, and continues to welcome', async () => {
    const { runs, created, finish } = await setup(true)
    const dialog = within(screen.getByRole('dialog'))
    expect(dialog.getByRole('heading', { name: 'Bring everything over' })).toBeTruthy()
    fireEvent.click(dialog.getByRole('checkbox', { name: 'Today tabs' }))
    fireEvent.click(dialog.getByRole('button', { name: 'Bring everything over' }))
    expect(runs).toEqual([{ source: 'arc', ...ALL_ITEMS, today: false }])
    await finish({ ok: true, value: RESULT })
    expect(dialog.getByRole('status')).toHaveTextContent('Imported 1 profile, 2 spaces, 4 pinned tabs, 1 Today tab, 2 favorites, 3 history entries and 2 bookmarks')
    expect(dialog.getByRole('status')).toHaveTextContent('Passwords and sign-ins were skipped')
    await act(async () => fireEvent.click(dialog.getByRole('button', { name: 'Reinstall' })))
    expect(created).toEqual([{ id: 'b'.repeat(32) }])
    expect(dialog.getByText('Installed')).toBeTruthy()
    expect(dialog.queryByRole('button', { name: 'Reinstall' })).toBeNull()
    fireEvent.click(dialog.getByRole('button', { name: 'Continue' }))
    expect(dialog.getByRole('heading', { name: 'Welcome to Rio' })).toBeTruthy()
  })

  it('turns a Reinstall row back after a no, to Try again when the store fails, and Installed when it lands', async () => {
    const { created, installs, finish } = await setup(true)
    const dialog = within(screen.getByRole('dialog'))
    fireEvent.click(dialog.getByRole('button', { name: 'Bring everything over' }))
    await finish({ ok: true, value: RESULT })
    installs.push({ ok: false, error: { code: 'rejected', reason: 'cancelled' } }, { ok: false, error: { code: 'rejected', reason: 'failed' } })
    await act(async () => fireEvent.click(dialog.getByRole('button', { name: 'Reinstall' })))
    await act(async () => fireEvent.click(dialog.getByRole('button', { name: 'Reinstall' })))
    await act(async () => fireEvent.click(dialog.getByRole('button', { name: 'Try again' })))
    expect(created).toHaveLength(3)
    expect(dialog.getByText('Installed')).toBeTruthy()
  })

  it('disables the row while the prompt is up', async () => {
    const { finish } = await setup(true)
    const dialog = within(screen.getByRole('dialog'))
    fireEvent.click(dialog.getByRole('button', { name: 'Bring everything over' }))
    await finish({ ok: true, value: RESULT })
    let answer: (r: IpcResult<null>) => void = () => undefined
    ;(clu().extensions as unknown as Record<string, () => Promise<unknown>>).installFromStore = () => new Promise((res) => (answer = res))
    fireEvent.click(dialog.getByRole('button', { name: 'Reinstall' }))
    expect(dialog.getByRole('button', { name: 'Installing…' })).toBeDisabled()
    await act(async () => answer({ ok: true, value: null }))
    expect(dialog.getByText('Installed')).toBeTruthy()
  })

  it('shows progress while it runs, and Not now moves on from there', async () => {
    const { runs } = await setup(true)
    const dialog = within(screen.getByRole('dialog'))
    fireEvent.click(dialog.getByRole('button', { name: 'Bring everything over' }))
    expect(runs).toHaveLength(1)
    expect(dialog.getByRole('status')).toHaveTextContent('Starting…')
    expect(dialog.getByRole('button', { name: 'Bringing it over…' })).toBeDisabled()
    const notNow = dialog.getByRole('button', { name: 'Not now' })
    expect(notNow).toBeEnabled()
    fireEvent.click(notNow)
    expect(dialog.getByRole('heading', { name: 'Welcome to Rio' })).toBeTruthy()
  })

  it('Not now moves on from the checklist and from the replace question', async () => {
    const first = await setup(true)
    fireEvent.click(within(screen.getByRole('dialog')).getByRole('button', { name: 'Not now' }))
    expect(within(screen.getByRole('dialog')).getByRole('heading', { name: 'Welcome to Rio' })).toBeTruthy()
    expect(first.runs).toEqual([])
    cleanup()

    const again = await setup(true, 2)
    const dialog = within(screen.getByRole('dialog'))
    fireEvent.click(dialog.getByRole('button', { name: 'Bring everything over' }))
    expect(dialog.getByRole('alertdialog', { name: 'Replace the previous import?' })).toHaveTextContent('The 2 profiles it made')
    fireEvent.click(dialog.getByRole('button', { name: 'Not now' }))
    expect(dialog.getByRole('heading', { name: 'Welcome to Rio' })).toBeTruthy()
    expect(again.runs).toEqual([])
  })

  it('opens on welcome when no other browser is found', async () => {
    await setup(false)
    expect(within(screen.getByRole('dialog')).getByRole('heading', { name: 'Welcome to Rio' })).toBeTruthy()
  })
})

const WIN = '00000000-0000-4000-8000-000000000001'
const FIRST = '00000000-0000-4000-8000-000000000002'
const SHOWN = '00000000-0000-4000-8000-000000000003'
const PROFILE = '00000000-0000-4000-8000-000000000004'

const click = (name: string) => fireEvent.click(within(screen.getByRole('dialog')).getByRole('button', { name }))
const heading = () => within(screen.getByRole('dialog')).getByRole('heading').textContent
const dots = () => screen.getByRole('list').getAttribute('aria-label')

describe('Onboarding asks once to bring everything over', () => {
  it('after the switch screen, Not now skips the Import step both ways and counts five steps', async () => {
    await setup(true)
    click('Not now')
    expect(dots()).toBe('Step 1 of 5')
    click('Get started')
    click('Continue')
    click('Continue')
    expect(heading()).toBe('Make Rio your default browser')
    click('Skip')
    expect(heading()).toBe("You're all set")
    expect(dots()).toBe('Step 5 of 5')
    expect(screen.getAllByRole('listitem')).toHaveLength(5)
    click('Back')
    expect(heading()).toBe('Make Rio your default browser')
  })

  it('after an import on the switch screen, the Import step is skipped as well', async () => {
    const { finish } = await setup(true)
    click('Bring everything over')
    await finish({ ok: true, value: RESULT })
    click('Continue')
    click('Get started')
    click('Continue')
    click('Continue')
    click('Skip')
    expect(heading()).toBe("You're all set")
  })

  it('after a failed import on the switch screen, the Import step still asks, in six steps', async () => {
    const { finish } = await setup(true)
    click('Bring everything over')
    await finish({ ok: true, value: { ...RESULT, error: 'Rio can hold 20 profiles' } })
    click('Continue')
    expect(dots()).toBe('Step 1 of 6')
    click('Get started')
    click('Continue')
    click('Continue')
    click('Skip')
    expect(heading()).toBe('Bring everything over')
    expect(dots()).toBe('Step 5 of 6')
  })

  it('when the import on the switch screen cannot start, the Import step still asks', async () => {
    const { finish } = await setup(true)
    click('Bring everything over')
    await finish({ ok: false, error: { code: 'rejected', message: 'busy', reason: 'busy' } } as IpcResult<SidebarImportResult>)
    click('Continue')
    click('Get started')
    click('Continue')
    click('Continue')
    click('Skip')
    expect(heading()).toBe('Bring everything over')
  })

  it('without the switch screen, the Import step is the one ask, in six steps', async () => {
    await setup(false)
    expect(dots()).toBe('Step 1 of 6')
    click('Get started')
    click('Continue')
    click('Continue')
    click('Skip')
    expect(heading()).toBe('Bring everything over')
    expect(dots()).toBe('Step 5 of 6')
    click('Skip')
    expect(heading()).toBe("You're all set")
  })

  // From Google Chrome opened Settings at General; it runs Import from Google Chrome, which opens the Chrome
  // import itself. The step offers only what detection found.
  const CHROME: Partial<ImportDetect> = {
    seen: { chrome: true, other: false }
  }
  const toImport = () => {
    click('Get started')
    click('Continue')
    click('Continue')
    click('Skip')
    expect(heading()).toBe('Bring everything over')
  }

  it('the Import step opens each source’s own import and ends setup', async () => {
    const { calls } = await setup(false, 0, {}, { seen: { chrome: true, other: true } })
    const runs: unknown[] = []
    ;(clu().commands as unknown as { run: (p: unknown) => Promise<unknown> }).run = async (p) => {
      runs.push(p)
      return { ok: true, value: null }
    }
    toImport()
    expect(within(screen.getByRole('dialog')).queryByRole('button', { name: 'Bring over spaces and tabs' })).toBeNull()
    await act(async () => click('From Google Chrome'))
    expect(runs).toEqual([{ id: 'settings.importChrome' }])
    expect(calls.some((c) => c.name === 'settings.open')).toBe(false)
    expect(calls.filter((c) => c.name === 'onboarding.complete')).toEqual([{ name: 'onboarding.complete', payload: { skipped: false } }])
    await act(async () => click('From another browser or a file'))
    expect(calls.filter((c) => c.name === 'settings.open')).toEqual([{ name: 'settings.open', payload: { section: 'advanced' } }])
  })

  it('names the browsers it found, on the switch screen, the Import step and the last one', async () => {
    const seen: ImportDetect['seen'] = { chrome: true, other: true, browsers: ['brave', 'firefox'], system: true }
    await setup(true, 0, {}, { seen })
    expect(within(screen.getByRole('dialog')).getByText(new RegExp(`^Rio found ${IMPORT_SIDEBAR_NAME} on this Mac`))).toBeTruthy()
    click('Not now')
    click('Get started')
    click('Continue')
    click('Continue')
    click('Skip')
    expect(within(screen.getByRole('dialog')).getByText(/^You can bring more over from Google Chrome, Brave, Firefox, and Safari at any time/)).toBeTruthy()
    cleanup()

    await setup(false, 0, {}, { seen })
    toImport()
    expect(within(screen.getByRole('dialog')).getByText(/^Rio found Google Chrome, Brave, Firefox, and Safari on this Mac\. Bring/)).toBeTruthy()
  })

  it('With no other browser the Import step says so and offers only files', async () => {
    await setup(false)
    toImport()
    const dialog = within(screen.getByRole('dialog'))
    expect(dialog.getByText(/Rio found no other browser on this Mac/)).toBeTruthy()
    expect(dialog.queryByRole('button', { name: 'From Google Chrome' })).toBeNull()
    expect(dialog.getByRole('button', { name: 'From an exported file' })).toBeTruthy()
  })

  // macOS shows "Data Access Blocked" on the first start of an app that reads inside other browsers' folders.
  it('asks only whether the other browsers are there, before the user picks one', async () => {
    const { looks } = await setup(true)
    expect(looks).toEqual([{ quick: true }])
  })

  it('shows a tile for each thing the running import brings', async () => {
    const { push, state } = await setup(true)
    click('Bring everything over')
    act(() =>
      push({
        kind: 'snapshot',
        rev: 2,
        state: {
          ...state,
          rev: 2,
          app: {
            ...state.app,
            import: {
              source: 'arc', phase: 'history', done: 0, total: 0, skipped: 0,
              steps: [{ id: 'spaces', state: 'done', count: 4 }, { id: 'history', state: 'working', count: 0 }, { id: 'passwords', state: 'waiting', count: 0 }, { id: 'cookies', state: 'failed', count: 0 }]
            }
          }
        }
      })
    )
    const tiles = within(screen.getByRole('list', { name: 'Import progress' })).getAllByRole('listitem')
    expect(tiles.map((t) => t.textContent)).toEqual(['Spaces4', 'HistoryWorking…', 'PasswordsWaiting', 'Sign-insNot allowed'])
  })

  it('An empty sidebar file says so, and the Import step still offers the rest', async () => {
    const { finish } = await setup(true, 0, {}, CHROME)
    click('Bring everything over')
    await finish({ ok: true, value: { ...RESULT, profiles: 0, spaces: 0, pinned: 0, today: 0, favorites: 0, history: 0, bookmarks: 0, extensions: [], secretsDenied: false } })
    expect(within(screen.getByRole('dialog')).getByRole('status')).toHaveTextContent('has no spaces or tabs to bring over')
    click('Continue')
    expect(dots()).toBe('Step 1 of 6')
    toImport()
    expect(within(screen.getByRole('dialog')).getByRole('button', { name: 'From Google Chrome' })).toBeTruthy()
  })

  it('After the switch screen the last step says where the other browsers are', async () => {
    await setup(true, 0, {}, CHROME)
    click('Not now')
    click('Get started')
    click('Continue')
    click('Continue')
    click('Skip')
    expect(heading()).toBe("You're all set")
    expect(within(screen.getByRole('dialog')).getByText(/Settings, Advanced, Import/)).toBeTruthy()
  })

  it('Not now leaves the import running, and the last step shows how it ended', async () => {
    const { finish } = await setup(true)
    click('Bring everything over')
    click('Not now')
    click('Get started')
    click('Continue')
    click('Continue')
    click('Skip')
    const dialog = within(screen.getByRole('dialog'))
    expect(dialog.getByRole('status')).toHaveTextContent('Your import is still running…')
    await finish({ ok: true, value: RESULT })
    expect(dialog.getByRole('status')).toHaveTextContent('Imported 1 profile, 2 spaces')
    expect(dialog.getByRole('button', { name: 'Reinstall' })).toBeTruthy()
  })

  it('Detection that answers late never pulls the user back to the switch screen', async () => {
    let answer: (r: unknown) => void = () => undefined
    const stub = stubClu()
    ;(stub.clu.import as unknown as Record<string, unknown>).detect = () => new Promise((res) => (answer = res))
    window.clu = stub.clu
    render(<Onboarding />)
    act(() => stub.push({ kind: 'snapshot', rev: 1, state: { ...defaultState(), rev: 1, app: { ...defaultState().app, onboarding: { show: true } } } }))
    click('Get started')
    await act(async () => answer({ ok: true, value: { chrome: { installed: [], profiles: [] }, arc: { found: true, previous: 0 }, sources: [], system: 'none', currentSpaceId: null } }))
    expect(heading()).toBe('Pick a look')
    click('Continue')
    click('Continue')
    click('Skip')
    // It is still the one ask, at its own step.
    expect(within(screen.getByRole('dialog')).getByRole('button', { name: 'Bring over spaces and tabs' })).toBeTruthy()
  })

  it('A search or an import that rejects leaves setup usable', async () => {
    await setup(true)
    ;(clu().import as unknown as Record<string, unknown>).run = async () => Promise.reject(new Error('gone'))
    await act(async () => click('Bring everything over'))
    expect(within(screen.getByRole('dialog')).getByRole('status')).toHaveTextContent('Rio couldn’t start the import.')
    click('Continue')
    expect(heading()).toBe('Welcome to Rio')
  })

  it('the Import step says so when the Chrome import does not open', async () => {
    await setup(false, 0, {}, CHROME)
    toImport()
    await act(async () => click('From Google Chrome'))
    expect(within(screen.getByRole('dialog')).getByRole('status')).toHaveTextContent('That did not open. You can import any time from Settings.')
  })
})

describe('Onboarding, open at login', () => {
  const toDefault = async (openAtLogin: OpenAtLogin) => {
    const app = { ...defaultState().app, onboarding: { show: true }, openAtLogin }
    const { push } = await setup(false, 0, { app })
    const asked: unknown[] = []
    const platform = clu().platform as unknown as Record<string, unknown>
    platform.setOpenAtLogin = async (p: { on: boolean }) => {
      asked.push(p)
      const status = p.on ? 'needs-approval' : 'off'
      push({ kind: 'snapshot', rev: 2, state: { ...defaultState(), rev: 2, app: { ...app, openAtLogin: status } } })
      return { ok: true, value: { status } }
    }
    click('Get started')
    click('Continue')
    await act(async () => click('Continue'))
    expect(heading()).toBe('Make Rio your default browser')
    return asked
  }

  it('is off until the user ticks it, and says when macOS wants a yes in System Settings', async () => {
    const asked = await toDefault('off')
    const dialog = within(screen.getByRole('dialog'))
    const box = dialog.getByRole('checkbox', { name: 'Open Rio at login' })
    expect(box).not.toBeChecked()
    expect(asked).toEqual([])
    await act(async () => fireEvent.click(box))
    expect(asked).toEqual([{ on: true }])
    expect(dialog.getByRole('status')).toHaveTextContent('Allow Rio in System Settings ▸ General ▸ Login Items.')
    expect(box).not.toBeChecked()
  })

  it('does not show in a build macOS cannot open at login', async () => {
    await toDefault('unavailable')
    expect(within(screen.getByRole('dialog')).queryByRole('checkbox')).toBeNull()
  })
})

describe('Onboarding, pick a look', () => {
  const space = (id: string) => defaultSpaceState({ id, name: id, icon: { kind: 'letter' }, color: 'blue', profileId: PROFILE, ephemeral: false })
  const look = async () => {
    cleanup()
    const r = await setup(false, 0, {
      windows: { [WIN]: defaultWindowState({ id: WIN, kind: 'main', private: false, activeSpaceId: SHOWN }) },
      spaces: { [FIRST]: space(FIRST), [SHOWN]: space(SHOWN) },
      spaceOrder: [FIRST, SHOWN]
    })
    click('Get started')
    expect(heading()).toBe('Pick a look')
    return r
  }

  // The look goes on the space the user lands on, and the browser opens the command bar there.
  it('after an import, themes the imported space and leaves the command bar to the browser', async () => {
    cleanup()
    const over = {
      windows: { [WIN]: defaultWindowState({ id: WIN, kind: 'main', private: false, activeSpaceId: FIRST }) },
      spaces: { [FIRST]: space(FIRST), [SHOWN]: space(SHOWN) },
      spaceOrder: [FIRST, SHOWN]
    }
    const r = await setup(true, 0, over)
    click('Bring everything over')
    await r.finish({ ok: true, value: { ...RESULT, mainSpaceId: SHOWN } })
    click('Continue')
    click('Get started')
    expect(screen.getByRole('group', { name: `Theme for ${SHOWN}` })).toBeTruthy()
    click('Continue')
    click('Continue')
    click('Skip')
    await act(async () => click('Start browsing'))
    expect(r.calls.filter((c) => c.name === 'onboarding.complete')).toHaveLength(1)
    expect(r.calls.some((c) => c.name === 'commands.run')).toBe(false)
  })

  const backdrop = () => document.querySelector<HTMLElement>('.clu-ob-bg') as HTMLElement
  const stops = () => [0, 1, 2].map((i) => backdrop().style.getPropertyValue(`--clu-theme-c${i}`))
  const grainLayer = () => backdrop().querySelector<HTMLElement>('.clu-theme-grain') as HTMLElement

  it('A space with no theme shows the legacy backdrop the sidebar shows', async () => {
    await look()
    const resolved = defaultState().app.appearance.resolved
    const legacy = themeStops(defaultThemeFor('blue'), resolved, true).map(rgbToHex)
    expect(legacy).not.toEqual(themeStops(defaultThemeFor('blue'), resolved, false).map(rgbToHex))
    expect(stops()).toEqual(legacy)
  })

  it('The backdrop and the swatches show the grain the space will have, at once, in light and dark', async () => {
    const r = await look()
    expect(grainLayer().style.backgroundImage).toContain(TILE)
    expect(Number(grainLayer().style.opacity)).toBe(grainAlpha(defaultThemeFor('blue').grain))
    const strip = () => document.querySelector<HTMLElement>('.clu-tp-strip') as HTMLElement
    expect(strip().style.getPropertyValue('--clu-tp-swatch-grain')).toBe(`url(${TILE})`)
    // The grain the editor commits (and the state's echo of it) repaints both before the next step.
    const editor = screen.getByRole('group', { name: `Theme for ${SHOWN}` })
    fireEvent.keyDown(within(editor).getByRole('slider', { name: 'Grain' }), { key: 'End' })
    const set = r.calls.filter((c) => c.name === 'theme.setSpaceTheme').map((c) => c.payload as { theme: SpaceTheme })
    const theme = set.at(-1)?.theme as SpaceTheme
    expect(theme.grain).toBe(1)
    // Only the grain moved, so the row keeps the default's colors and the untouched tint.
    expect(theme.colors).toEqual(defaultThemeFor('blue').colors)
    expect(strip().style.getPropertyValue('--clu-tp-swatch-grain-opacity')).toBe(String(grainAlpha(1)))
    const base = { ...defaultState(), rev: 1, app: { ...defaultState().app, onboarding: { show: true } } }
    const at = (rev: number, resolved: 'light' | 'dark') => ({
      ...base,
      rev,
      app: { ...base.app, appearance: { ...base.app.appearance, resolved } },
      windows: { [WIN]: defaultWindowState({ id: WIN, kind: 'main', private: false, activeSpaceId: SHOWN }) },
      spaces: { [FIRST]: space(FIRST), [SHOWN]: { ...space(SHOWN), theme } },
      spaceOrder: [FIRST, SHOWN]
    })
    for (const [rev, resolved] of [[2, 'light'], [3, 'dark']] as const) {
      act(() => r.push({ kind: 'snapshot', rev, state: at(rev, resolved) }))
      expect(stops()).toEqual(themeStops(theme, resolved, true).map(rgbToHex))
      expect(Number(grainLayer().style.opacity)).toBe(grainAlpha(1))
      expect(backdrop().dataset.colors).toBe(String(theme.colors.length))
    }
    expect(heading()).toBe('Pick a look')
  })

  it('Shows the whole space theme editor, every control of it, on the space this window shows', async () => {
    await look()
    const editor = screen.getByRole('group', { name: `Theme for ${SHOWN}` })
    expect(editor.hasAttribute('data-inline')).toBe(true)
    expect(editor.style.width).toBe('356px')
    expect(within(editor).getByTestId('theme-field')).toBeTruthy()
    expect(within(editor).getAllByRole('radio').map((r) => r.getAttribute('aria-label'))).toEqual(['Auto', 'Light', 'Dark'])
    expect(within(editor).getByRole('button', { name: 'Add color' })).toBeTruthy()
    expect(within(editor).getByRole('button', { name: 'Remove color' })).toBeTruthy()
    expect(within(editor).getByRole('button', { name: 'Previous presets' })).toBeTruthy()
    expect(within(editor).getByRole('button', { name: 'Next presets' })).toBeTruthy()
    // All 5 pages of 9 swatches, not only the first page.
    expect(editor.querySelectorAll('.clu-tp-swatch')).toHaveLength(SWATCH_PAGES.length * 9)
    expect(within(editor).getByRole('slider', { name: 'Intensity' })).toBeTruthy()
    expect(within(editor).getByRole('slider', { name: 'Grain' })).toBeTruthy()
    // No separate popover to open any more, and the heading keeps focus, not the main handle.
    expect(screen.queryByRole('button', { name: 'More colors' })).toBeNull()
    expect(document.activeElement?.tagName).toBe('H1')
  })

  it('a swatch, + and the intensity commit to the space this window shows; Esc does not close the editor', async () => {
    const { calls } = await look()
    const editor = screen.getByRole('group', { name: `Theme for ${SHOWN}` })
    fireEvent.click(editor.querySelector(`[data-swatch="${SWATCH_PAGES[0]?.colors[2]}"]`) as HTMLElement)
    fireEvent.click(within(editor).getByRole('button', { name: 'Add color' }))
    fireEvent.keyDown(within(editor).getByRole('slider', { name: 'Intensity' }), { key: 'End' })
    const set = calls.filter((c) => c.name === 'theme.setSpaceTheme').map((c) => c.payload as { spaceId: string; theme: SpaceTheme })
    expect(set).toHaveLength(3)
    expect(set.every((p) => p.spaceId === SHOWN)).toBe(true)
    expect(set[1]?.theme.colors).toHaveLength(2)
    expect(set[2]?.theme.intensity).toBe(1)
    fireEvent.keyDown(editor, { key: 'Escape' })
    expect(screen.getByRole('group', { name: `Theme for ${SHOWN}` })).toBeTruthy()
    expect(calls.some((c) => c.name === 'theme.openPicker')).toBe(false)
  })
})
