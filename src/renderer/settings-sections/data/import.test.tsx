// Import section (data-t6): profiles from detection, the settings tab's space as the default target,
// missing files disable their box, Import sends the choices and shows the summary, progress shows while running, and
// nothing found says so.
import { act, cleanup, fireEvent, render, screen, within } from '@testing-library/react'
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest'
import type { IpcResult } from '../../../shared/ipc'
import { IMPORT_BROWSER_NAMES, IMPORT_SIDEBAR_NAME, IMPORT_SYSTEM_NAME } from '../../../shared/import-names'
import { IMPORT_BROWSERS, type ImportDetect, type ImportResult, type SidebarImportResult } from '../../../shared/ipc/data'
import { defaultSpaceState, defaultState, type CluState } from '../../../shared/state'
import { stubClu } from '../../../test-utils/stubClu'
import { ArcImport, ChromeImportSection, ImportSection, progressText } from './import'
import { clu } from '../../common/clu'
import { ALL_ITEMS } from '../../common/SwitchImport'

const S1 = 'aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaaa'
const S2 = 'bbbbbbbb-bbbb-4bbb-8bbb-bbbbbbbbbbbb'
const PRIV = 'cccccccc-cccc-4ccc-8ccc-cccccccccccc'
const PROFILE = 'dddddddd-dddd-4ddd-8ddd-dddddddddddd'
const space = (id: string, name: string, ephemeral = false) =>
  defaultSpaceState({ id, name, icon: { kind: 'letter', value: name[0] ?? 'S' } as never, color: 'blue' as never, profileId: PROFILE, ephemeral })

const DETECT: ImportDetect = {
  chrome: {
    installed: ['stable'],
    profiles: [
      { channel: 'stable', dir: 'Default', name: 'Personal', hasBookmarks: true, hasHistory: false },
      { channel: 'stable', dir: 'Profile 1', name: 'Work', hasBookmarks: true, hasHistory: true }
    ]
  },
  arc: { found: false, previous: 0 }, sources: [], system: 'none',
  currentSpaceId: S2
}

async function setup(detect: ImportDetect = DETECT, ui = <ImportSection />) {
  const stub = stubClu()
  const runs: unknown[] = []
  let finish: (r: IpcResult<ImportResult | SidebarImportResult>) => void = () => undefined
  const area = stub.clu.import as unknown as Record<string, (p: unknown) => Promise<unknown>>
  area.detect = async () => ({ ok: true, value: detect })
  area.run = (p) => {
    runs.push(p)
    return new Promise((res) => (finish = res))
  }
  let opened: (r: IpcResult<null>) => void = () => undefined
  const passwordOpens: unknown[] = []
  area.openPasswords = (p) => {
    passwordOpens.push(p ?? {})
    return new Promise((res) => (opened = res))
  }
  window.clu = stub.clu
  let state: CluState = { ...defaultState(), rev: 1, spaces: { [S1]: space(S1, 'Home'), [S2]: space(S2, 'Research'), [PRIV]: space(PRIV, 'Private', true) }, spaceOrder: [S1, S2, PRIV] }
  const push = (s: Partial<CluState> = {}) => {
    state = { ...state, ...s, rev: state.rev + 1 }
    act(() => stub.push({ kind: 'snapshot', rev: state.rev, state }))
  }
  render(ui)
  // Detection resolves first; the cards mount and subscribe to state after it.
  await act(async () => undefined)
  push()
  return {
    runs,
    push,
    finish: (r: IpcResult<ImportResult | SidebarImportResult>) => act(async () => finish(r)),
    passwordOpens,
    opened: (r: IpcResult<null>) => act(async () => opened(r))
  }
}

let revealed: Element[] = []
beforeEach(() => {
  revealed = []
  Element.prototype.scrollIntoView = vi.fn(function (this: Element) {
    revealed.push(this)
  })
})
afterEach(() => {
  delete (Element.prototype as { scrollIntoView?: unknown }).scrollIntoView
})

const chromeCard = () => within(screen.getByRole('group', { name: 'Google Chrome' }))
const sidebarCard = () => within(screen.getByRole('group', { name: `Sidebar file from ${IMPORT_SIDEBAR_NAME}` }))
const SIDEBAR_RESULT: SidebarImportResult = {
  profiles: 2,
  spaces: 4,
  pinned: 10,
  today: 3,
  favorites: 3,
  history: 3,
  bookmarks: 0,
  searchEngine: null,
  extensions: [],
  passwords: 0,
  cookies: 0,
  secretsDenied: false,
  secretsSkipped: 0,
  skipped: { unsupported: 2, missing: 1, cycles: 1, badUrls: 1, overCap: 0, duplicates: 1, historyFiles: 0 },
  error: null
}

describe('Import section', () => {
  it('lists profiles and non-private spaces, defaulting to the settings tab’s space', async () => {
    await setup()
    const profile = await screen.findByRole('combobox', { name: 'Google Chrome profile' })
    expect([...(profile as HTMLSelectElement).options].map((o) => o.text)).toEqual(['Personal', 'Work'])
    const target = chromeCard().getByRole('combobox', { name: 'Into space' }) as HTMLSelectElement
    expect([...target.options].map((o) => o.text)).toEqual(['Home', 'Research'])
    expect(target.value).toBe(S2)
    // Default has no History file.
    expect(screen.getByRole('checkbox', { name: 'History (last 90 days)' })).toBeDisabled()
    expect(screen.getByRole('checkbox', { name: 'Bookmarks' })).toBeChecked()
  })

  it('imports the chosen profile into the chosen space and shows the summary', async () => {
    const { runs, push, finish } = await setup()
    fireEvent.change(await screen.findByRole('combobox', { name: 'Google Chrome profile' }), { target: { value: 'stable/Profile 1' } })
    expect(screen.getByRole('checkbox', { name: 'History (last 90 days)' })).toBeChecked()
    fireEvent.click(chromeCard().getByRole('button', { name: 'Import' }))
    expect(runs).toEqual([{ source: 'chrome', channel: 'stable', profileDir: 'Profile 1', bookmarks: true, history: true, tabs: true, passwords: true, cookies: true, autofill: true, searchEngine: true, targetSpaceId: S2 }])
    expect(chromeCard().getByRole('button', { name: 'Importing…' })).toBeDisabled()
    push({ app: { ...defaultState().app, import: { source: 'chrome', phase: 'bookmarks', done: 500, total: 1200, skipped: 0 } } })
    expect(chromeCard().getByRole('status')).toHaveTextContent('Importing bookmarks… 500 of 1,200')
    await finish({ ok: true, value: { bookmarks: 13, history: 4, passwords: 0, cookies: 0, secretsDenied: false, skipped: 2, error: null } })
    expect(chromeCard().getByRole('status')).toHaveTextContent('Imported 13 bookmarks and 4 history entries (2 skipped)')
  })

  it('sends the saved addresses and the default search engine as the user left them', async () => {
    const { runs } = await setup()
    fireEvent.change(await screen.findByRole('combobox', { name: 'Google Chrome profile' }), { target: { value: 'stable/Profile 1' } })
    for (const name of ['Bookmarks', 'Saved addresses', 'Default search engine']) expect(chromeCard().getByRole('checkbox', { name })).toBeChecked()
    for (const name of ['History (last 90 days)', 'Saved passwords', 'Sign-ins (cookies, site storage, permissions), so sites stay signed in', 'Saved addresses', 'Default search engine']) {
      fireEvent.click(chromeCard().getByRole('checkbox', { name }))
    }
    fireEvent.click(chromeCard().getByRole('button', { name: 'Import' }))
    expect(runs).toEqual([{ source: 'chrome', channel: 'stable', profileDir: 'Profile 1', bookmarks: true, history: false, tabs: true, passwords: false, cookies: false, autofill: false, searchEngine: false, targetSpaceId: S2 }])
  })

  it('unticking everything disables Import; an error result shows inline as an error', async () => {
    const { runs, finish } = await setup()
    fireEvent.click(await screen.findByRole('checkbox', { name: 'Bookmarks' }))
    fireEvent.click(screen.getByRole('checkbox', { name: 'Saved passwords' }))
    fireEvent.click(chromeCard().getByRole('checkbox', { name: 'Saved addresses' }))
    fireEvent.click(chromeCard().getByRole('checkbox', { name: 'Default search engine' }))
    fireEvent.click(chromeCard().getByRole('checkbox', { name: 'Open tabs, as Today tabs' }))
    expect(chromeCard().getByRole('button', { name: 'Import' })).toBeEnabled()
    fireEvent.click(screen.getByRole('checkbox', { name: /^Sign-ins/ }))
    expect(chromeCard().getByRole('button', { name: 'Import' })).toBeDisabled()
    fireEvent.click(screen.getByRole('checkbox', { name: 'Bookmarks' }))
    fireEvent.change(chromeCard().getByRole('combobox', { name: 'Into space' }), { target: { value: S1 } })
    fireEvent.click(chromeCard().getByRole('button', { name: 'Import' }))
    expect(runs[0]).toMatchObject({ profileDir: 'Default', bookmarks: true, history: false, passwords: false, cookies: false, targetSpaceId: S1 })
    await finish({ ok: true, value: { bookmarks: 0, history: 0, passwords: 0, cookies: 0, secretsDenied: false, skipped: 0, error: 'Chrome’s Bookmarks file is damaged.' } })
    expect(chromeCard().getByRole('status')).toHaveTextContent('Import stopped: Chrome’s Bookmarks file is damaged.')
    expect(chromeCard().getByRole('status')).toHaveClass('clu-settings-error')
  })

  // The sign-ins come over with the rest, and a denied keychain prompt says so.
  it('says how many passwords and cookies came over', async () => {
    const { finish } = await setup()
    expect(await screen.findByRole('checkbox', { name: 'Saved passwords' })).toBeChecked()
    expect(screen.getByRole('checkbox', { name: /^Sign-ins/ })).toBeChecked()
    fireEvent.click(chromeCard().getByRole('button', { name: 'Import' }))
    await finish({ ok: true, value: { bookmarks: 13, history: 0, passwords: 3, cookies: 1200, secretsDenied: false, skipped: 1, error: null } })
    expect(chromeCard().getByRole('status')).toHaveTextContent('Imported 13 bookmarks, 0 history entries, 3 saved passwords and 1,200 cookies (1 skipped)')
    expect(chromeCard().getByRole('status')).not.toHaveTextContent('were skipped')
  })

  it('says passwords and sign-ins were skipped when keychain access was denied', async () => {
    const { runs, finish } = await setup()
    await screen.findByRole('combobox', { name: 'Google Chrome profile' })
    fireEvent.click(chromeCard().getByRole('button', { name: 'Import' }))
    expect(runs[0]).toMatchObject({ passwords: true, cookies: true })
    await finish({ ok: true, value: { bookmarks: 13, history: 0, passwords: 0, cookies: 0, secretsDenied: true, skipped: 0, error: null } })
    expect(chromeCard().getByRole('status')).toHaveTextContent(
      'Imported 13 bookmarks and 0 history entries. Passwords and sign-ins were skipped because keychain access wasn’t allowed.'
    )
    expect(chromeCard().getByRole('status')).not.toHaveClass('clu-settings-error')
  })

  it('says when no Chrome profile was found', async () => {
    await setup({ chrome: { installed: [], profiles: [] }, arc: { found: false, previous: 0 }, sources: [], system: 'none', currentSpaceId: null })
    const chrome = within(await screen.findByRole('group', { name: 'Google Chrome' }))
    expect(chrome.getByRole('status')).toHaveTextContent('Google Chrome isn’t installed on this Mac.')
    const sidebar = within(screen.getByRole('group', { name: `Sidebar file from ${IMPORT_SIDEBAR_NAME}` }))
    expect(sidebar.getByRole('status')).toHaveTextContent(`No sidebar file from ${IMPORT_SIDEBAR_NAME} was found on this Mac.`)
    expect(chrome.queryByRole('button', { name: 'Import' })).toBeNull()
    expect(sidebar.queryByRole('button', { name: 'Import' })).toBeNull()
    // A CSV file needs no other browser on this Mac.
    expect(within(screen.getByRole('group', { name: 'Import passwords from a CSV file' })).getByRole('button', { name: 'Import' })).toBeEnabled()
  })
})

// Import from Google Chrome (#import-chrome) opens the Chrome import itself, not a page to look for it on.
describe('Import from Google Chrome', () => {
  it('shows the Chrome import first: the profile, what to bring, Import, then the result, and the CSV passwords', async () => {
    const { runs, finish, passwordOpens } = await setup(DETECT, <ChromeImportSection />)
    const section = within(screen.getByRole('region', { name: 'Import from Google Chrome' }))
    expect(section.getByRole('heading', { name: 'Import from Google Chrome' })).toBeInTheDocument()
    expect(revealed).toContain(screen.getByRole('region', { name: 'Import from Google Chrome' }))
    // No sidebar file card here: this is the Chrome import.
    expect(screen.queryByRole('group', { name: `Sidebar file from ${IMPORT_SIDEBAR_NAME}` })).toBeNull()
    fireEvent.change(section.getByRole('combobox', { name: 'Google Chrome profile' }), { target: { value: 'stable/Profile 1' } })
    expect(section.getByRole('checkbox', { name: 'Bookmarks' })).toBeChecked()
    expect(section.getByRole('checkbox', { name: 'History (last 90 days)' })).toBeChecked()
    fireEvent.click(chromeCard().getByRole('button', { name: 'Import' }))
    expect(runs[0]).toEqual({ source: 'chrome', channel: 'stable', profileDir: 'Profile 1', bookmarks: true, history: true, tabs: true, passwords: true, cookies: true, autofill: true, searchEngine: true, targetSpaceId: S2 })
    await finish({ ok: true, value: { bookmarks: 3, history: 5, passwords: 0, cookies: 0, secretsDenied: false, skipped: 0, error: null } })
    expect(chromeCard().getByRole('status')).toHaveTextContent('3 bookmarks')
    fireEvent.click(within(section.getByRole('group', { name: 'Import passwords from a CSV file' })).getByRole('button', { name: 'Import' }))
    expect(passwordOpens).toHaveLength(1)
  })

  it('says so when Google Chrome is not installed', async () => {
    await setup({ chrome: { installed: [], profiles: [] }, arc: { found: false, previous: 0 }, sources: [], system: 'none', currentSpaceId: null }, <ChromeImportSection />)
    expect(chromeCard().getByRole('status')).toHaveTextContent('Google Chrome isn’t installed on this Mac.')
    expect(chromeCard().queryByRole('button', { name: 'Import' })).toBeNull()
  })

  // Chrome there but with nothing in it is not "isn't installed".
  it('says Google Chrome is installed when it has no profile with data', async () => {
    await setup({ chrome: { installed: ['stable'], profiles: [] }, arc: { found: false, previous: 0 }, sources: [], system: 'none', currentSpaceId: null }, <ChromeImportSection />)
    expect(chromeCard().getByRole('status')).toHaveTextContent(
      'Google Chrome is installed, but no profile has bookmarks, history, passwords or other data to import yet.'
    )
    expect(chromeCard().queryByRole('button', { name: 'Import' })).toBeNull()
  })

  // Beta, Dev and Canary keep their own folders; their profiles name their app and import from it.
  it('lists every channel’s profiles, named by app, and imports from the chosen channel', async () => {
    const { runs } = await setup(
      {
        chrome: {
          installed: ['stable', 'beta'],
          profiles: [
            { channel: 'stable', dir: 'Default', name: 'Personal', hasBookmarks: true, hasHistory: true },
            { channel: 'beta', dir: 'Default', name: 'Personal', hasBookmarks: false, hasHistory: true },
            { channel: 'beta', dir: 'Work', name: 'Work', hasBookmarks: false, hasHistory: false }
          ]
        },
        arc: { found: false, previous: 0 }, sources: [], system: 'none',
        currentSpaceId: S2
      },
      <ChromeImportSection />
    )
    const profile = screen.getByRole('combobox', { name: 'Google Chrome profile' }) as HTMLSelectElement
    expect([...profile.options].map((o) => o.text)).toEqual(['Personal (Google Chrome)', 'Personal (Google Chrome Beta)', 'Work (Google Chrome Beta)'])
    fireEvent.change(profile, { target: { value: 'beta/Default' } })
    expect(screen.getByRole('checkbox', { name: 'Bookmarks' })).toBeDisabled()
    fireEvent.click(chromeCard().getByRole('button', { name: 'Import' }))
    expect(runs[0]).toMatchObject({ source: 'chrome', channel: 'beta', profileDir: 'Default', bookmarks: false, history: true })
    // A profile with only passwords or cookies still imports them.
    fireEvent.change(profile, { target: { value: 'beta/Work' } })
    expect(screen.getByRole('checkbox', { name: 'History (last 90 days)' })).toBeDisabled()
  })

  it('says so when Rio couldn’t look', async () => {
    const stub = stubClu()
    ;(stub.clu.import as unknown as Record<string, () => Promise<unknown>>).detect = async () => ({ ok: false, error: { code: 'internal', message: 'x' } })
    window.clu = stub.clu
    render(<ChromeImportSection />)
    await act(async () => undefined)
    expect(screen.getByText('Rio couldn’t look for other browsers.')).toBeInTheDocument()
  })
})

describe('Import section, sidebar file', () => {
  it('imports the sidebar file with its Today tabs and history, and shows progress and the summary', async () => {
    const { runs, push, finish } = await setup({ ...DETECT, arc: { found: true, previous: 0 } })
    expect(sidebarCard().getByText(/with what you tick below\. The other browser’s files are only read\./)).toBeTruthy()
    fireEvent.click(sidebarCard().getByRole('button', { name: 'Bring everything over' }))
    expect(runs).toEqual([{ source: 'arc', ...ALL_ITEMS }])
    expect(sidebarCard().getByRole('button', { name: 'Importing…' })).toBeDisabled()
    push({ app: { ...defaultState().app, import: { source: 'arc', phase: 'reading', done: 0, total: 0, skipped: 0 } } })
    expect(sidebarCard().getByRole('status')).toHaveTextContent('Reading the sidebar file…')
    // The Chrome card doesn't show the other import's progress.
    expect(chromeCard().getByRole('status')).toHaveTextContent('')
    push({ app: { ...defaultState().app, import: { source: 'arc', phase: 'history', done: 16, total: 16, skipped: 6 } } })
    expect(sidebarCard().getByRole('status')).toHaveTextContent('Importing history…')
    await finish({ ok: true, value: SIDEBAR_RESULT })
    expect(sidebarCard().getByRole('status')).toHaveTextContent(
      'Imported 2 profiles, 4 spaces, 10 pinned tabs, 3 Today tabs, 3 favorites and 3 history entries (6 skipped)'
    )
  })

  it('counts a History file it could not read as skipped', async () => {
    const { finish } = await setup({ ...DETECT, arc: { found: true, previous: 0 } })
    fireEvent.click(sidebarCard().getByRole('button', { name: 'Bring everything over' }))
    await finish({ ok: true, value: { ...SIDEBAR_RESULT, history: 0, skipped: { ...SIDEBAR_RESULT.skipped, historyFiles: 1 } } })
    expect(sidebarCard().getByRole('status')).toHaveTextContent('3 favorites and 0 history entries (7 skipped)')
  })

  it('keeps the result in view as the import adds profiles above it', async () => {
    const { push, finish } = await setup({ ...DETECT, arc: { found: true, previous: 0 } })
    fireEvent.click(sidebarCard().getByRole('button', { name: 'Bring everything over' }))
    expect(revealed).toEqual([])
    await finish({ ok: true, value: SIDEBAR_RESULT })
    const row = sidebarCard().getByRole('status').closest('.clu-group-row')
    expect(revealed).toEqual([row])
    push({ profiles: { [PROFILE]: { id: PROFILE } as never, other: { id: 'other' } as never } })
    expect(revealed).toEqual([row, row])
  })

  it('shows an unsupported file as an error, and a busy start', async () => {
    const { finish } = await setup({ ...DETECT, arc: { found: true, previous: 0 } })
    fireEvent.click(sidebarCard().getByRole('button', { name: 'Bring everything over' }))
    await finish({ ok: true, value: { ...SIDEBAR_RESULT, profiles: 0, spaces: 0, pinned: 0, favorites: 0, error: "This sidebar file format isn't supported" } })
    expect(sidebarCard().getByRole('status')).toHaveTextContent("Import stopped: This sidebar file format isn't supported")
    expect(sidebarCard().getByRole('status')).toHaveClass('clu-switch-error')
    fireEvent.click(sidebarCard().getByRole('button', { name: 'Bring everything over' }))
    await finish({ ok: false, error: { code: 'rejected', reason: 'busy' } })
    expect(sidebarCard().getByRole('status')).toHaveTextContent('An import is already running.')
  })
})

describe('Import section, sidebar re-import', () => {
  it('asks before replacing an earlier import, and replaces it only after Replace', async () => {
    const { runs, finish } = await setup({ ...DETECT, arc: { found: true, previous: 10 } })
    fireEvent.click(sidebarCard().getByRole('button', { name: 'Bring everything over' }))
    expect(runs).toEqual([])
    const ask = sidebarCard().getByRole('alertdialog', { name: 'Replace the previous import?' })
    expect(ask).toHaveTextContent('The 10 profiles it made, with their spaces and tabs, are removed and everything comes over again.')
    // Right under the button, above the long checklist, so Cancel and Replace show without scrolling.
    const list = sidebarCard().getByRole('group', { name: 'What comes over' })
    expect(ask.compareDocumentPosition(list) & Node.DOCUMENT_POSITION_FOLLOWING).toBeTruthy()
    fireEvent.click(within(ask).getByRole('button', { name: 'Cancel' }))
    expect(sidebarCard().queryByRole('alertdialog')).toBeNull()
    expect(runs).toEqual([])
    fireEvent.click(sidebarCard().getByRole('button', { name: 'Bring everything over' }))
    fireEvent.click(sidebarCard().getByRole('button', { name: 'Replace' }))
    expect(runs).toEqual([{ source: 'arc', ...ALL_ITEMS, replace: true }])
    await finish({ ok: true, value: { ...SIDEBAR_RESULT, profiles: 4 } })
    expect(sidebarCard().queryByRole('alertdialog')).toBeNull()
  })

  it('asks on the second run after a first import in the same session', async () => {
    const { runs, finish } = await setup({ ...DETECT, arc: { found: true, previous: 0 } })
    fireEvent.click(sidebarCard().getByRole('button', { name: 'Bring everything over' }))
    expect(runs).toEqual([{ source: 'arc', ...ALL_ITEMS }])
    await finish({ ok: true, value: { ...SIDEBAR_RESULT, profiles: 4 } })
    fireEvent.click(sidebarCard().getByRole('button', { name: 'Bring everything over' }))
    expect(runs).toHaveLength(1)
    expect(sidebarCard().getByRole('alertdialog')).toHaveTextContent('The 4 profiles it made')
  })
})

describe('Import section, sidebar passwords and sign-ins', () => {
  it('sends the ticked boxes, shows the keychain wait, and counts passwords and cookies in the summary', async () => {
    const { runs, push, finish } = await setup({ ...DETECT, arc: { found: true, previous: 0 } })
    fireEvent.click(sidebarCard().getByRole('checkbox', { name: 'Sign-ins (cookies, site storage, permissions), so sites stay logged in' }))
    fireEvent.click(sidebarCard().getByRole('button', { name: 'Bring everything over' }))
    expect(runs).toEqual([{ source: 'arc', ...ALL_ITEMS, cookies: false }])
    push({ app: { ...defaultState().app, import: { source: 'arc', phase: 'keychain', done: 16, total: 16, skipped: 0 } } })
    expect(sidebarCard().getByRole('status')).toHaveTextContent('Waiting for keychain access… macOS asks you to allow it.')
    push({ app: { ...defaultState().app, import: { source: 'arc', phase: 'secrets', done: 16, total: 16, skipped: 0 } } })
    expect(sidebarCard().getByRole('status')).toHaveTextContent('Importing passwords and sign-ins…')
    await finish({ ok: true, value: { ...SIDEBAR_RESULT, passwords: 40, cookies: 0, secretsSkipped: 2 } })
    expect(sidebarCard().getByRole('status')).toHaveTextContent(
      'Imported 2 profiles, 4 spaces, 10 pinned tabs, 3 Today tabs, 3 favorites, 3 history entries and 40 saved passwords (8 skipped)'
    )
  })

  it('says passwords and sign-ins were skipped when keychain access was denied', async () => {
    const { finish } = await setup({ ...DETECT, arc: { found: true, previous: 0 } })
    fireEvent.click(sidebarCard().getByRole('button', { name: 'Bring everything over' }))
    await finish({ ok: true, value: { ...SIDEBAR_RESULT, secretsDenied: true } })
    expect(sidebarCard().getByRole('status')).toHaveTextContent(
      '3 favorites and 3 history entries (6 skipped) Passwords and sign-ins were skipped because keychain access wasn’t allowed.'
    )
  })

  it('unticking both leaves out the keychain note', async () => {
    const { runs } = await setup({ ...DETECT, arc: { found: true, previous: 0 } })
    expect(sidebarCard().getByText(/macOS asks you once/)).toBeTruthy()
    fireEvent.click(sidebarCard().getByRole('checkbox', { name: 'Saved passwords' }))
    fireEvent.click(sidebarCard().getByRole('checkbox', { name: 'Sign-ins (cookies, site storage, permissions), so sites stay logged in' }))
    expect(sidebarCard().queryByText(/macOS asks you once/)).toBeNull()
    fireEvent.click(sidebarCard().getByRole('button', { name: 'Bring everything over' }))
    expect(runs).toEqual([{ source: 'arc', ...ALL_ITEMS, passwords: false, cookies: false }])
  })

  it('lists every item with a checkbox, sends the unticked ones as off, and lists extensions to reinstall', async () => {
    const { runs, finish } = await setup({ ...DETECT, arc: { found: true, previous: 0 } })
    for (const name of ['Pinned tabs and folders', 'Favorites', 'Today tabs', 'Bookmarks', 'History', 'Saved addresses', 'Default search engine', 'Extensions, to reinstall from the Chrome Web Store']) {
      expect(sidebarCard().getByRole('checkbox', { name })).toBeChecked()
    }
    expect(sidebarCard().getByRole('checkbox', { name: 'Profiles' })).toBeDisabled()
    fireEvent.click(sidebarCard().getByRole('checkbox', { name: 'History' }))
    fireEvent.click(sidebarCard().getByRole('checkbox', { name: 'Default search engine' }))
    fireEvent.click(sidebarCard().getByRole('checkbox', { name: 'Saved addresses' }))
    fireEvent.click(sidebarCard().getByRole('button', { name: 'Bring everything over' }))
    expect(runs).toEqual([{ source: 'arc', ...ALL_ITEMS, history: false, searchEngine: false, autofill: false }])
    await finish({ ok: true, value: { ...SIDEBAR_RESULT, bookmarks: 5, searchEngine: 'Kagi', extensions: [{ id: 'a'.repeat(32), name: 'Notes' }] } })
    expect(sidebarCard().getByRole('status')).toHaveTextContent(
      '3 history entries and 5 bookmarks (6 skipped) Kagi is now the default search engine. 1 extension to reinstall below.'
    )
    // Reinstall from a later import shows the store's install prompt too, and the row turns to Installed.
    const asked: unknown[] = []
    ;(clu().extensions as unknown as Record<string, (p: unknown) => Promise<unknown>>).installFromStore = async (p) => {
      asked.push(p)
      return { ok: true, value: null }
    }
    const list = within(sidebarCard().getByRole('list', { name: 'Extensions to reinstall' }))
    await act(async () => fireEvent.click(list.getByRole('button', { name: 'Reinstall' })))
    expect(asked).toEqual([{ id: 'a'.repeat(32) }])
    expect(list.getByText('Installed')).toBeTruthy()
  })
})

describe('Import section, passwords', () => {
  const passwordsCard = () => within(screen.getByRole('group', { name: 'Import passwords from a CSV file' }))

  it('opens Chromium’s password import, showing only its label and state', async () => {
    const { passwordOpens, opened } = await setup()
    expect(passwordsCard().queryByRole('status')).toBeNull()
    expect(passwordsCard().queryByText(/\./)).toBeNull()
    fireEvent.click(passwordsCard().getByRole('button', { name: 'Import' }))
    expect(passwordOpens).toEqual([{}])
    expect(passwordsCard().getByRole('button', { name: 'Opening…' })).toBeDisabled()
    await opened({ ok: true, value: null })
    expect(passwordsCard().getByRole('button', { name: 'Import' })).toBeEnabled()
    expect(passwordsCard().queryByRole('status')).toBeNull()
  })

  it('says so when the import page did not open, and can try again', async () => {
    const { passwordOpens, opened } = await setup()
    fireEvent.click(passwordsCard().getByRole('button', { name: 'Import' }))
    await opened({ ok: false, error: { code: 'not-implemented' } })
    expect(passwordsCard().getByRole('status')).toHaveTextContent('The password import didn’t open.')
    fireEvent.click(passwordsCard().getByRole('button', { name: 'Import' }))
    expect(passwordOpens).toHaveLength(2)
    await opened({ ok: true, value: null })
    expect(passwordsCard().queryByRole('status')).toBeNull()
  })
})

describe('progressText', () => {
  it('reads, then counts', () => {
    expect(progressText(null)).toBeNull()
    expect(progressText({ source: 'chrome', phase: 'history', done: 0, total: 0, skipped: 0 })).toBe('Reading history…')
    expect(progressText({ source: 'chrome', phase: 'history', done: 1000, total: 4000, skipped: 0 })).toBe('Importing history… 1,000 of 4,000')
    expect(progressText({ source: 'chrome', phase: 'keychain', done: 0, total: 0, skipped: 0 })).toBe('Waiting for keychain access… macOS asks you to allow it.')
    expect(progressText({ source: 'chrome', phase: 'secrets', done: 0, total: 0, skipped: 0 })).toBe('Importing passwords and sign-ins…')
    expect(progressText({ source: 'arc', phase: 'writing', done: 0, total: 12, skipped: 0 })).toBe('Adding spaces and tabs…')
    expect(progressText({ source: 'arc', phase: 'history', done: 12, total: 12, skipped: 0 })).toBe('Importing history…')
    expect(progressText({ source: 'chrome', phase: 'site data', done: 0, total: 0, skipped: 0 })).toBe('Bringing over site data…')
    expect(progressText({ source: 'arc', phase: 'site data', done: 0, total: 0, skipped: 0 })).toBe('Bringing over site data…')
  })
})

// Settings, General's Import from Arc for a Rio past its first run, the first run's switch in place.
describe('ArcImport', () => {
  async function arc(open: boolean, found = true) {
    const stub = stubClu()
    const runs: unknown[] = []
    const area = stub.clu.import as unknown as Record<string, (p: unknown) => Promise<unknown>>
    let detects = 0
    area.detect = async () => {
      detects++
      return { ok: true, value: { ...DETECT, arc: { found, previous: 0 } } }
    }
    area.run = async (p) => {
      runs.push(p)
      return { ok: true, value: SIDEBAR_RESULT }
    }
    window.clu = stub.clu
    const view = render(<ArcImport open={open} />)
    await act(async () => undefined)
    act(() => stub.push({ kind: 'snapshot', rev: 1, state: { ...defaultState(), rev: 1 } }))
    return { runs, view, detects: () => detects }
  }
  const card = () => within(screen.getByRole('group', { name: 'Import from Arc' }))

  it('is one row until opened; opening shows the checklist and Bring everything over, which runs the import', async () => {
    const { runs, detects } = await arc(false)
    expect(detects()).toBe(0)
    expect(card().queryByRole('button', { name: 'Bring everything over' })).toBeNull()
    fireEvent.click(card().getByRole('button', { name: 'Import…' }))
    await act(async () => undefined)
    expect(card().getByRole('group', { name: 'What comes over' })).toBeTruthy()
    fireEvent.click(card().getByRole('checkbox', { name: 'History' }))
    fireEvent.click(card().getByRole('button', { name: 'Bring everything over' }))
    await act(async () => undefined)
    expect(runs).toEqual([{ source: 'arc', ...ALL_ITEMS, history: false }])
    expect(card().getByRole('status')).toHaveTextContent('Imported 2 profiles, 4 spaces')
  })

  it('opens on its own when the command bar asked for it, and says when nothing was found', async () => {
    const { view } = await arc(true, false)
    expect(card().getByRole('status')).toHaveTextContent(`No sidebar file from ${IMPORT_SIDEBAR_NAME} was found on this Mac.`)
    expect(revealed).toEqual([view.container.firstElementChild])
  })
})

const OTHERS: ImportDetect = {
  ...DETECT,
  sources: [
    {
      browser: 'edge',
      passwords: true,
      siteData: true,
      lastUsedAt: Date.UTC(2026, 11, 20, 12),
      profiles: [{ dir: 'Default', name: 'Personal', hasBookmarks: true, hasHistory: true, hasTabs: true }]
    },
    {
      browser: 'firefox',
      passwords: false,
      siteData: false,
      lastUsedAt: null,
      profiles: [{ dir: 'x1.default-release', name: 'default-release', hasBookmarks: true, hasHistory: true, hasTabs: false }]
    }
  ]
}
const card = (name: string) => within(screen.getByRole('group', { name }))
const PLAIN: ImportResult = { bookmarks: 2, history: 0, passwords: 0, cookies: 0, secretsDenied: false, skipped: 0, error: null }

describe('Import section, other browsers and files', () => {
  it('names the browser of a profile, also when there is only one', async () => {
    await setup({ ...OTHERS, sources: OTHERS.sources.slice(1) })
    const profile = card('Another browser').getByRole('combobox', { name: 'Another browser’s profile' }) as HTMLSelectElement
    expect([...profile.options].map((o) => o.text)).toEqual(['Firefox, default-release'])
    expect(IMPORT_BROWSERS.map((b) => IMPORT_BROWSER_NAMES[b]).filter((n) => !n)).toEqual([])
    expect(new Set(Object.values(IMPORT_BROWSER_NAMES)).size).toBe(IMPORT_BROWSERS.length)
  })

  it('lists the other browsers’ profiles with their browser’s name and imports the picked one with what it can give', async () => {
    const { runs, finish } = await setup(OTHERS)
    const other = card('Another browser')
    const profile = other.getByRole('combobox', { name: 'Another browser’s profile' }) as HTMLSelectElement
    expect([...profile.options].map((o) => o.text)).toEqual(['Microsoft Edge, Personal (last used Dec 20, 2026)', 'Firefox, default-release'])
    fireEvent.change(profile, { target: { value: 'firefox/x1.default-release' } })
    for (const name of ['Open tabs, as Today tabs', 'Saved passwords', 'Saved addresses', 'Default search engine']) {
      expect(other.getByRole('checkbox', { name })).toBeDisabled()
      expect(other.getByRole('checkbox', { name })).not.toBeChecked()
    }
    expect(other.getByText(/passwords come over from a CSV file its browser exports/)).toBeInTheDocument()
    fireEvent.click(other.getByRole('button', { name: 'Import' }))
    expect(runs).toEqual([
      { source: 'browser', browser: 'firefox', profileDir: 'x1.default-release', bookmarks: true, history: true, tabs: false, passwords: false, cookies: true, autofill: false, searchEngine: false, targetSpaceId: S2 }
    ])
    await finish({ ok: true, value: { ...PLAIN, tabs: 3, skipped: 1, skippedItems: [{ title: 'Reading helper', reason: 'address' }] } })
    expect(other.getByRole('status')).toHaveTextContent('Imported 2 bookmarks, 0 history entries and 3 open tabs (1 skipped)')
    expect(within(other.getByRole('list', { name: 'Skipped', hidden: true })).getByText('Not a web page')).toBeInTheDocument()
  })

  it('offers a profile’s own spaces and passwords when it has them', async () => {
    const base = { hasBookmarks: true, hasHistory: true, hasTabs: true }
    const own: ImportDetect['sources'][number] = {
      browser: 'firefox',
      passwords: true,
      siteData: false,
      lastUsedAt: null,
      profiles: [
        { dir: 'x1.default-release', name: 'Main', ...base, hasPasswords: true, hasSpaces: true },
        { dir: 'x2', name: 'Second', ...base, hasPasswords: false, hasSpaces: false }
      ]
    }
    const { runs, finish } = await setup({ ...OTHERS, sources: [...OTHERS.sources.slice(0, 1), own] })
    const other = card('Another browser')
    const profile = other.getByRole('combobox', { name: 'Another browser’s profile' })
    expect(other.queryByRole('checkbox', { name: /Its spaces/ })).toBeNull()
    fireEvent.change(profile, { target: { value: 'firefox/x2' } })
    expect(other.getByRole('checkbox', { name: 'Saved passwords' })).toBeDisabled()
    fireEvent.change(profile, { target: { value: 'firefox/x1.default-release' } })
    expect(other.getByRole('checkbox', { name: 'Saved passwords' })).toBeChecked()
    expect(other.getByRole('checkbox', { name: /Its spaces/ })).toBeChecked()
    fireEvent.click(other.getByRole('button', { name: 'Import' }))
    expect(runs).toEqual([expect.objectContaining({ browser: 'firefox', spaces: true, passwords: true })])
    await finish({ ok: true, value: { ...PLAIN, spaces: 2, spaceTabs: 9, favorites: 1, archivedTabs: 3, passwordsLocked: true } })
    expect(other.getByRole('status')).toHaveTextContent('2 spaces, 9 tabs in them, 1 favorite and 3 archived tabs')
    expect(other.getByRole('status')).toHaveTextContent('The passwords have a primary password, so export them to a CSV file there and import that.')
  })

  it('shows no card for other browsers when there is none', async () => {
    await setup()
    expect(screen.queryByRole('group', { name: 'Another browser' })).toBeNull()
    expect(screen.queryByRole('group', { name: IMPORT_SYSTEM_NAME })).toBeNull()
  })

  it('imports an exported file or folder, and says nothing when the user picks none', async () => {
    const { runs, finish } = await setup()
    const file = card('Exported file')
    fireEvent.click(file.getByRole('button', { name: 'Choose file…' }))
    await finish({ ok: false, error: { code: 'rejected', reason: 'cancelled' } })
    expect(file.getByRole('status')).toHaveTextContent('')
    fireEvent.click(file.getByRole('button', { name: 'Choose folder…' }))
    expect(runs).toEqual([
      { source: 'file', folder: false, targetSpaceId: S2 },
      { source: 'file', folder: true, targetSpaceId: S2 }
    ])
    await finish({ ok: true, value: PLAIN })
    expect(file.getByRole('status')).toHaveTextContent('Imported 2 bookmarks and 0 history entries')
  })

  it('sends the user to Full Disk Access for the browser that comes with macOS, and imports once it can read it', async () => {
    await setup({ ...DETECT, system: 'denied' })
    const open = vi.fn(async () => ({ ok: true, value: null }))
    ;(clu().import as unknown as Record<string, unknown>).openDiskAccess = open
    const denied = card(IMPORT_SYSTEM_NAME)
    expect(denied.queryByRole('button', { name: 'Import' })).toBeNull()
    await act(async () => fireEvent.click(denied.getByRole('button', { name: 'Open System Settings' })))
    expect(open).toHaveBeenCalledTimes(1)
    cleanup()
    const { runs } = await setup({ ...DETECT, system: 'readable' })
    fireEvent.click(card(IMPORT_SYSTEM_NAME).getByRole('button', { name: 'Import' }))
    expect(runs).toEqual([{ source: 'system', targetSpaceId: S2 }])
  })

  it('a call that rejects ends the wait with an error, for the search and for the run', async () => {
    await setup()
    ;(clu().import as unknown as Record<string, unknown>).run = async () => Promise.reject(new Error('gone'))
    await act(async () => fireEvent.click(chromeCard().getByRole('button', { name: 'Import' })))
    expect(chromeCard().getByRole('status')).toHaveTextContent('Rio couldn’t start the import.')
    expect(chromeCard().getByRole('button', { name: 'Import' })).toBeEnabled()
    cleanup()
    const stub = stubClu()
    ;(stub.clu.import as unknown as Record<string, unknown>).detect = async () => Promise.reject(new Error('gone'))
    window.clu = stub.clu
    render(<ImportSection />)
    await act(async () => undefined)
    expect(screen.getByText('Rio couldn’t look for other browsers.')).toBeInTheDocument()
  })
})

describe('Import section, picking spaces and retrying passwords', () => {
  const ARC: ImportDetect = { ...DETECT, arc: { found: true, previous: 0 } }
  const preview = (value: unknown) => {
    ;(clu().import as unknown as Record<string, unknown>).preview = async () => ({ ok: true, value })
  }
  const SPACES = [
    { key: 'a', name: 'Work', emoji: '💼', pinned: 6, today: 2 },
    { key: 'b', name: '', emoji: null, pinned: 1, today: 0 }
  ]

  it('reads the spaces only when asked, and sends the ticked ones', async () => {
    const { runs } = await setup(ARC)
    preview({ spaces: SPACES, error: null })
    await act(async () => fireEvent.click(sidebarCard().getByRole('button', { name: 'Choose spaces…' })))
    const list = within(sidebarCard().getByRole('group', { name: 'Spaces to bring' }))
    fireEvent.click(list.getByRole('checkbox', { name: /Work/ }))
    fireEvent.click(list.getByRole('checkbox', { name: /Untitled space/ }))
    expect(sidebarCard().getByRole('button', { name: 'Bring everything over' })).toBeDisabled()
    fireEvent.click(list.getByRole('checkbox', { name: /Work/ }))
    fireEvent.click(sidebarCard().getByRole('button', { name: 'Bring everything over' }))
    expect(runs).toEqual([{ source: 'arc', ...ALL_ITEMS, spaces: ['a'] }])
  })

  it('shows each space as the sidebar will, following the checklist, and asks whose passwords to bring', async () => {
    const { runs } = await setup(ARC)
    const row = (title: string, folder = false, depth = 0) => ({ title, folder, depth, icon: folder ? '✈️' : null })
    preview({
      spaces: [{ ...SPACES[0], profileKey: 'p1', theme: null, pinnedRows: [row('Trips', true), row('Trains', false, 1)], todayRows: [row('News')] }, { ...SPACES[1], profileKey: 'p2' }],
      profiles: [{ key: 'p1', name: 'Personal', favorites: ['Mail'] }, { key: 'p2', name: '', favorites: [] }],
      error: null
    })
    await act(async () => fireEvent.click(sidebarCard().getByRole('button', { name: 'Choose spaces…' })))
    const list = within(sidebarCard().getByRole('group', { name: 'Spaces to bring' }))
    expect(list.getAllByRole('list', { name: 'Pinned' })[0]).toHaveTextContent('✈️ TripsTrains5 more')
    expect(list.getAllByRole('list', { name: 'Favorites' })).toHaveLength(1)
    fireEvent.click(sidebarCard().getByRole('checkbox', { name: 'Favorites' }))
    fireEvent.click(sidebarCard().getByRole('checkbox', { name: 'Today tabs' }))
    expect(list.queryByRole('list', { name: 'Favorites' })).toBeNull()
    expect(list.queryByRole('list', { name: 'Today' })).toBeNull()
    const who = within(sidebarCard().getByRole('group', { name: 'Passwords and sign-ins from' }))
    fireEvent.click(who.getByRole('checkbox', { name: 'Profile 2' }))
    fireEvent.click(sidebarCard().getByRole('button', { name: 'Bring everything over' }))
    expect(runs).toEqual([{ source: 'arc', ...ALL_ITEMS, favorites: false, today: false, secretProfiles: ['p1'] }])
  })

  it('says so when the spaces can’t be read, and still tries the whole file', async () => {
    const { runs } = await setup(ARC)
    preview({ spaces: [], error: 'x' })
    await act(async () => fireEvent.click(sidebarCard().getByRole('button', { name: 'Choose spaces…' })))
    expect(sidebarCard().getByRole('alert')).toHaveTextContent('Rio couldn’t read the spaces in the other browser’s file.')
    fireEvent.click(sidebarCard().getByRole('button', { name: 'Bring everything over' }))
    expect(runs).toEqual([{ source: 'arc', ...ALL_ITEMS }])
  })

  const PROFILES = [{ key: 'p1', name: 'Personal', favorites: [] }, { key: 'p2', name: 'Client', favorites: [] }]

  // What isn't picked would not come back, so an import of part of the file never replaces the earlier one.
  it.each([
    ['a space', 'Spaces to bring', /Work/, { spaces: ['b'] }],
    ['a profile’s sign-ins', 'Passwords and sign-ins from', 'Client', { secretProfiles: ['p1'] }]
  ])('adds to an earlier import, never replaces it, once %s is unticked', async (_what, group, box, sent) => {
    const { runs } = await setup({ ...DETECT, arc: { found: true, previous: 3 } })
    preview({ spaces: SPACES, profiles: PROFILES, error: null })
    await act(async () => fireEvent.click(sidebarCard().getByRole('button', { name: 'Choose spaces…' })))
    fireEvent.click(within(sidebarCard().getByRole('group', { name: group })).getByRole('checkbox', { name: box }))
    fireEvent.click(sidebarCard().getByRole('button', { name: 'Bring everything over' }))
    expect(runs).toEqual([])
    const ask = within(sidebarCard().getByRole('alertdialog', { name: 'Add to the previous import?' }))
    expect(ask.getByText(/nothing is removed/)).toBeInTheDocument()
    expect(ask.queryByRole('button', { name: 'Replace' })).toBeNull()
    fireEvent.click(ask.getByRole('button', { name: 'Add' }))
    expect(runs).toEqual([{ source: 'arc', ...ALL_ITEMS, ...sent }])
  })

  it('never offers Replace after the spaces couldn’t be read', async () => {
    const { runs } = await setup({ ...DETECT, arc: { found: true, previous: 3 } })
    preview({ spaces: [], error: 'x' })
    await act(async () => fireEvent.click(sidebarCard().getByRole('button', { name: 'Choose spaces…' })))
    fireEvent.click(sidebarCard().getByRole('button', { name: 'Bring everything over' }))
    expect(sidebarCard().queryByRole('button', { name: 'Replace' })).toBeNull()
    fireEvent.click(sidebarCard().getByRole('button', { name: 'Add' }))
    expect(runs).toEqual([{ source: 'arc', ...ALL_ITEMS }])
  })

  it('Replace says when only the ticked items come back', async () => {
    await setup({ ...DETECT, arc: { found: true, previous: 1 } })
    fireEvent.click(sidebarCard().getByRole('checkbox', { name: 'History' }))
    fireEvent.click(sidebarCard().getByRole('button', { name: 'Bring everything over' }))
    expect(sidebarCard().getByRole('alertdialog')).toHaveTextContent('The profile it made, with its spaces and tabs, is removed and only what you ticked comes over again.')
  })

  // A denied keychain prompt no longer means replacing the whole import to get the passwords.
  it('tries only the passwords and sign-ins again after a denied prompt, and replaces nothing', async () => {
    const { runs, finish } = await setup(ARC)
    fireEvent.click(sidebarCard().getByRole('button', { name: 'Bring everything over' }))
    await finish({ ok: true, value: { ...SIDEBAR_RESULT, secretsDenied: true, skippedItems: [{ title: 'Shopping list', reason: 'kind' }] } })
    fireEvent.click(sidebarCard().getByRole('button', { name: 'Try passwords and sign-ins again' }))
    const none = Object.fromEntries(Object.keys(ALL_ITEMS).map((k) => [k, false]))
    expect(runs[1]).toEqual({ source: 'arc', ...none, passwords: true, cookies: true, secretsOnly: true })
    await finish({ ok: true, value: { ...SIDEBAR_RESULT, profiles: 0, spaces: 0, passwords: 3, cookies: 2 } })
    expect(sidebarCard().getByRole('status')).toHaveTextContent('Imported 3 saved passwords and 2 cookies.')
    expect(sidebarCard().queryByRole('button', { name: 'Try passwords and sign-ins again' })).toBeNull()
    // The first run's skipped list stays.
    expect(sidebarCard().getByText('Shopping list')).toBeInTheDocument()
  })

  it('offers only passwords and sign-ins beside Replace for an import from another day', async () => {
    const { runs } = await setup({ ...DETECT, arc: { found: true, previous: 2 } })
    fireEvent.click(sidebarCard().getByRole('button', { name: 'Bring everything over' }))
    fireEvent.click(sidebarCard().getByRole('button', { name: 'Only passwords and sign-ins' }))
    expect(runs).toEqual([expect.objectContaining({ source: 'arc', secretsOnly: true, pinned: false })])
    expect(runs[0]).not.toHaveProperty('replace')
  })

  it('says an empty sidebar file is empty', async () => {
    const { finish } = await setup(ARC)
    fireEvent.click(sidebarCard().getByRole('button', { name: 'Bring everything over' }))
    await finish({
      ok: true,
      value: { ...SIDEBAR_RESULT, profiles: 0, spaces: 0, pinned: 0, today: 0, favorites: 0, history: 0, skipped: { ...SIDEBAR_RESULT.skipped, unsupported: 0, missing: 0, cycles: 0, badUrls: 0, duplicates: 0 } }
    })
    expect(sidebarCard().getByRole('status')).toHaveTextContent('The other browser’s sidebar file has no spaces or tabs to bring over.')
  })
})
