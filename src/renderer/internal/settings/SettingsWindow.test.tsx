// The app settings window: the tab row and its title, each tab's rows saving through
// settings.set with the right key and scope, a refused write reverting with its error, the profile list, the links to
// Chromium's settings, the AI and Links switches, and the Shortcuts tab's search, recording, conflicts and resets.
import { act, cleanup, fireEvent, render, screen, within } from '@testing-library/react'
import { beforeEach, describe, expect, it } from 'vitest'
import type { IpcResult } from '../../../shared/ipc'
import { IMPORT_SIDEBAR_NAME } from '../../../shared/import-names'
import { defaultProfileState, defaultSpaceState, defaultTabState, defaultState, type CluState } from '../../../shared/state'
import type { Json } from '../../../shared/types'
import { stubClu } from '../../../test-utils/stubClu'
import { resetProfileChoice } from '../../settings-sections/data/parts/profile'
import { ESSENTIAL_SHORTCUTS, matchesQuery, shortcutRows } from './panes/ShortcutsPane'
import { initialTab, SettingsWindow } from './SettingsWindow'
import { spaceCounts } from './panes/ProfilesPane'
import { BETA_FEATURES, SHIPPED_BETA_FEATURES } from './panes/AiPane'
import { readSetting, settingDef } from '../../../shared/settings'
import { commandEntry } from '../../../shared/commands'
import { KNOWN_LISTS } from '../../../shared/filterLists'

const BETA_KEYS = ['agentControl', 'notchCommandBar', 'notchNowPlaying', 'spotlight', 'focusFilters', 'menuBarExtra', 'shortcuts', 'skills', 'shareToRio', 'peekReader', 'librarySearch', 'spacePrivacy', 'askOnPage'].map((k) => `beta.${k}`)
const SHIP_KEYS = ['agentControl', 'notchCommandBar', 'menuBarExtra', 'shortcuts', 'shareToRio', 'peekReader', 'librarySearch'].map((k) => `beta.${k}`)
// Held until polished: no row, and the key reads off whatever is stored.
const HELD_KEYS = ['notchNowPlaying', 'spotlight', 'focusFilters', 'skills', 'spacePrivacy', 'askOnPage', 'tidyPreview'].map((k) => `beta.${k}`)
const A = 'aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaaa'
const B = 'bbbbbbbb-bbbb-4bbb-8bbb-bbbbbbbbbbbb'
const P = 'cccccccc-cccc-4ccc-8ccc-cccccccccccc'
const S1 = 'dddddddd-dddd-4ddd-8ddd-dddddddddddd'
const S2 = 'eeeeeeee-eeee-4eee-8eee-eeeeeeeeeeee'
type SetCall = { key: string; scope: string; value: Json }

function setup(opts: { hash?: string; profiles?: number; settings?: CluState['settings']; reply?: (c: SetCall) => IpcResult<null>; alwaysAllowed?: CluState['agent']['alwaysAllowed']; app?: Partial<CluState['app']>; overrides?: Parameters<typeof stubClu>[0]; state?: Partial<CluState>; languages?: string[] } = {}) {
  const rules = { always: ['es'], never: ['de'], sites: ['news.example.com'] }
  history.replaceState(null, '', opts.hash ?? '#general')
  const stub = stubClu({ 'agent.removeAlways': () => null, 'agent.listSetups': () => ({ agents: [], problem: null }), 'agent.listNotes': () => ({ notes: [] }), 'import.detect': () => ({ chrome: { installed: [], profiles: [] }, arc: { found: false, previous: 0 }, sources: [], system: 'none', currentSpaceId: null }), 'settings.openBrowser': () => null, 'settings.openProfilesHelp': () => null, 'browsingData.open': () => null, 'tweaks.list': () => [], 'watches.list': () => [], 'translate.languages': () => ({ languages: opts.languages ?? ['de', 'en', 'fr'] }), 'translate.rules': () => rules, 'translate.removeRule': () => null, 'translate.openLanguageSettings': () => null, ...opts.overrides })
  const calls: SetCall[] = []
  const profiles: CluState['profiles'] = {
    [A]: defaultProfileState({ id: A, name: 'Personal', isDefault: true, ephemeral: false }),
    [P]: defaultProfileState({ id: P, name: 'Private', isDefault: false, ephemeral: true })
  }
  if ((opts.profiles ?? 1) > 1) profiles[B] = defaultProfileState({ id: B, name: 'Work', isDefault: false, ephemeral: false })
  const spaces = {
    [S1]: defaultSpaceState({ id: S1, name: 'Home', icon: { kind: 'letter', value: 'H' } as never, color: 'blue' as never, profileId: A, ephemeral: false }),
    [S2]: defaultSpaceState({ id: S2, name: 'Read', icon: { kind: 'letter', value: 'R' } as never, color: 'blue' as never, profileId: A, ephemeral: false })
  }
  const base = defaultState()
  let state: CluState = { ...base, rev: 1, app: { ...base.app, ...opts.app }, profiles, spaces, agent: { ...base.agent, alwaysAllowed: opts.alwaysAllowed ?? [] }, settings: opts.settings ?? { global: {}, byProfile: {} }, ...opts.state }
  const push = () => act(() => stub.push({ kind: 'snapshot', rev: state.rev, state }))
  ;(stub.clu.settings as unknown as { set: (p: SetCall) => Promise<IpcResult<null>> }).set = async (p) => {
    calls.push(p)
    const r = opts.reply?.(p) ?? { ok: true, value: null }
    if (r.ok) {
      const settings = structuredClone(state.settings)
      if (p.scope === 'global') settings.global[p.key] = p.value
      else settings.byProfile[p.scope] = { ...settings.byProfile[p.scope], [p.key]: p.value }
      state = { ...state, rev: state.rev + 1, settings }
      queueMicrotask(push)
    }
    return r
  }
  window.clu = stub.clu
  render(<SettingsWindow />)
  push()
  return { calls, stub, push }
}

const flush = () => act(async () => {
  await Promise.resolve()
  await Promise.resolve()
})

beforeEach(() => resetProfileChoice())

describe('the window', () => {
  it('shows Rio’s eight tabs in order, no account tab, and the hash picks one', () => {
    setup({ hash: '#shortcuts' })
    const tabs = screen.getAllByRole('tab')
    expect(tabs.map((t) => t.textContent)).toEqual(['General', 'Profiles', 'New features (beta)', 'Agents', 'Links', 'Shortcuts', 'Icon', 'Advanced'])
    expect(screen.getByRole('tab', { name: 'Shortcuts' })).toHaveAttribute('aria-selected', 'true')
    expect(document.title).toBe('Shortcuts')
  })
  it('switches tabs on click and with the arrow keys, and the title follows', () => {
    setup()
    expect(document.title).toBe('General')
    fireEvent.click(screen.getByRole('tab', { name: 'Links' }))
    expect(document.title).toBe('Links')
    expect(location.hash).toBe('#links')
    fireEvent.keyDown(screen.getByRole('tab', { name: 'Links' }), { key: 'ArrowRight' })
    expect(screen.getByRole('tab', { name: 'Shortcuts' })).toHaveAttribute('aria-selected', 'true')
    fireEvent.keyDown(screen.getByRole('tab', { name: 'Shortcuts' }), { key: 'ArrowLeft' })
    expect(document.title).toBe('Links')
  })
  it('reopens on the last tab used when settings.open names none', () => {
    expect(initialTab('', 'shortcuts')).toBe('shortcuts')
    expect(initialTab('#links', 'shortcuts')).toBe('links')
    expect(initialTab('', 'junk')).toBe('general')
    expect(initialTab('', null)).toBe('general')
    localStorage.clear()
    setup({ hash: '#ai' })
    expect(localStorage.getItem('clu.settings.lastTab')).toBe('ai')
  })
  it('falls back to General for a junk hash, and follows a later hash change (settings.open on an open window)', () => {
    setup({ hash: '#nope' })
    expect(document.title).toBe('General')
    act(() => {
      history.replaceState(null, '', '#ai')
      window.dispatchEvent(new HashChangeEvent('hashchange'))
    })
    expect(screen.getByRole('tab', { name: 'New features (beta)' })).toHaveAttribute('aria-selected', 'true')
  })
})

describe('General', () => {
  it('is short cards: the update and quit switches first, Previews and Profile Settings last', () => {
    setup()
    expect(screen.getByRole('switch', { name: 'Warn before quitting' })).toBeInTheDocument()
    expect(screen.queryByRole('switch', { name: /Picture in Picture/i })).toBeNull()
    expect(screen.queryByRole('combobox', { name: 'Appearance' })).toBeNull()
    expect(screen.queryByRole('heading', { name: 'Import' })).toBeNull()
    expect(screen.getByText('Manage your default search engine, Auto-Archive, and downloads in Profile Settings.')).toBeInTheDocument()
  })
  it('says what happens when Rio opens: restoring windows is on, starting on a new tab is off', async () => {
    const { calls } = setup()
    expect(screen.getByRole('heading', { name: 'When Rio opens' })).toBeInTheDocument()
    expect(screen.getByRole('switch', { name: 'Restore windows from the last session' })).toHaveAttribute('aria-checked', 'true')
    const fresh = screen.getByRole('switch', { name: 'Start on a new tab' })
    expect(fresh).toHaveAttribute('aria-checked', 'false')
    fireEvent.click(fresh)
    await flush()
    expect(calls).toEqual([{ scope: 'global', key: 'general.startOnNewTab', value: true }])
  })
  it.each([
    ['on', 'true', null],
    ['off', 'false', null],
    ['needs-approval', 'false', 'Allow Rio in System Settings ▸ General ▸ Login Items.'],
    ['unavailable', 'false', 'This copy of Rio can’t open at login. Move Rio to Applications first.']
  ] as const)('Open Rio at login shows what macOS says: %s', (openAtLogin, checked, note) => {
    setup({ app: { openAtLogin } })
    const row = screen.getByRole('switch', { name: 'Open Rio at login' })
    expect(row).toHaveAttribute('aria-checked', checked)
    expect(row.hasAttribute('disabled')).toBe(openAtLogin === 'unavailable')
    if (note) expect(screen.getByText(note)).toBeInTheDocument()
  })
  it('Open Rio at login asks macOS, and says so when it refuses', async () => {
    const { stub } = setup({ app: { openAtLogin: 'off' }, overrides: { 'platform.setOpenAtLogin': () => ({ status: 'failed' }) } })
    fireEvent.click(screen.getByRole('switch', { name: 'Open Rio at login' }))
    await flush()
    expect(stub.calls).toContainEqual({ name: 'platform.setOpenAtLogin', payload: { on: true } })
    expect(screen.getByRole('alert')).toHaveTextContent('macOS didn’t accept the change.')
    expect(screen.getByRole('switch', { name: 'Open Rio at login' })).toHaveAttribute('aria-checked', 'false')
  })
  it('Automatically update Rio comes first with its info glyph, is on by default and writes its global key', async () => {
    const { calls } = setup()
    const update = screen.getByRole('switch', { name: 'Automatically update Rio' })
    expect(update).toHaveAttribute('aria-checked', 'true')
    expect(update.compareDocumentPosition(screen.getByRole('switch', { name: 'Warn before quitting' })) & Node.DOCUMENT_POSITION_FOLLOWING).toBeTruthy()
    expect(document.querySelector('[data-info]')?.getAttribute('title')).toMatch(/^Rio checks for updates every hour/)
    fireEvent.click(update)
    await flush()
    expect(calls.at(-1)).toEqual({ key: 'general.autoUpdate', scope: 'global', value: false })
    expect(screen.getByRole('switch', { name: 'Automatically update Rio' })).toHaveAttribute('aria-checked', 'false')
  })
  it('Previews Settings… goes to the New features (beta) tab and Profile Settings… to the Profiles tab', () => {
    setup()
    fireEvent.click(screen.getByRole('button', { name: 'Previews Settings…' }))
    expect(screen.getByRole('tab', { name: 'New features (beta)' })).toHaveAttribute('aria-selected', 'true')
    fireEvent.click(screen.getByRole('tab', { name: 'General' }))
    fireEvent.click(screen.getByRole('button', { name: 'Profile Settings…' }))
    expect(screen.getByRole('tab', { name: 'Profiles' })).toHaveAttribute('aria-selected', 'true')
  })
  it('ends with the import row; #import-arc, the command bar’s import command, opens it on General', async () => {
    setup()
    const row = within(screen.getByRole('group', { name: 'Import from Arc' }))
    expect(row.getByRole('button', { name: 'Import…' })).toBeInTheDocument()
    expect(row.queryByRole('button', { name: 'Bring everything over' })).toBeNull()
    act(() => {
      history.replaceState(null, '', '#import-arc')
      window.dispatchEvent(new HashChangeEvent('hashchange'))
    })
    await flush()
    expect(screen.getByRole('tab', { name: 'General' })).toHaveAttribute('aria-selected', 'true')
    // The stub finds no other browser, so the opened card says so.
    expect(screen.getByText(`No sidebar file from ${IMPORT_SIDEBAR_NAME} was found on this Mac.`)).toBeInTheDocument()
  })
  // Import from Google Chrome (and Import from Another Browser…) load #import-chrome: the Chrome import
  // itself, first, on load and on a window already open.
  it('opens at #import-chrome with the Chrome import first, and moves an open window there', async () => {
    setup({ hash: '#import-chrome' })
    await flush()
    const region = screen.getByRole('region', { name: 'Import from Google Chrome' })
    expect(within(region).getByRole('group', { name: 'Google Chrome' })).toHaveTextContent('Google Chrome isn’t installed on this Mac')
    expect(region.compareDocumentPosition(screen.getByRole('switch', { name: 'Warn before quitting' })) & Node.DOCUMENT_POSITION_FOLLOWING).toBeTruthy()
    cleanup()
    setup()
    await flush()
    expect(screen.queryByRole('region', { name: 'Import from Google Chrome' })).toBeNull()
    act(() => {
      history.replaceState(null, '', '#import-chrome')
      window.dispatchEvent(new HashChangeEvent('hashchange'))
    })
    await flush()
    expect(screen.getByRole('region', { name: 'Import from Google Chrome' })).toBeInTheDocument()
  })
  it('opens at #import-arc on General with the import open', async () => {
    setup({ hash: '#import-arc' })
    await flush()
    expect(screen.getByRole('tab', { name: 'General' })).toHaveAttribute('aria-selected', 'true')
    expect(screen.getByRole('group', { name: 'Import from Arc' })).toBeInTheDocument()
    // The stub finds no other browser, so the opened card says so.
    expect(screen.getByText(`No sidebar file from ${IMPORT_SIDEBAR_NAME} was found on this Mac.`)).toBeInTheDocument()
  })
})

describe('Advanced', () => {
  it('saves Appearance as a global setting and reverts with an error when refused', async () => {
    const { calls } = setup({ hash: '#advanced', reply: (c) => (c.value === 'dark' ? { ok: false, error: { code: 'bad-payload' } } : { ok: true, value: null }) })
    const select = screen.getByRole('combobox', { name: 'Appearance' }) as HTMLSelectElement
    expect(select.value).toBe('auto')
    fireEvent.change(select, { target: { value: 'light' } })
    await flush()
    expect(calls.at(-1)).toEqual({ key: 'appearance.mode', scope: 'global', value: 'light' })
    expect(select.value).toBe('light')
    fireEvent.change(select, { target: { value: 'dark' } })
    await flush()
    expect(select.value).toBe('light')
    expect(screen.getByRole('alert')).toHaveTextContent('That value isn’t allowed')
  })
  it('opens with the design’s switches in its three cards, in its order, each with its colored tile', () => {
    setup({ hash: '#advanced' })
    const switches = screen.getAllByRole('switch').map((s) => s.getAttribute('aria-label') ?? s.textContent)
    expect(switches).toEqual([
      'Haptic feedback when reordering tabs',
      'Haptic feedback when switching spaces',
      'Swipe in the sidebar to switch spaces and open the Library',
      'Move the window by the top of a page',
      'Move the window by the sidebar’s empty space',
      'Show full URL when Toolbar is enabled',
      'Enable Picture in Picture when you leave a video tab',
      'Enable Site tweaks on websites you visit',
      // Rio's own sections, below the main cards.
      'Show websites dark',
      'Keep loaded tabs in view in closed folders',
      'Show site icons on closed folders',
      'Show the player in the sidebar',
      'Player in the space’s color',
      'Show recent tabs before you type',
      'Find only tabs of the space you are in',
      'Offer to translate pages in languages you don’t read',
      'Block ads and trackers',
      'Ads',
      'Trackers',
      'Hide cookie banners'
    ])
    const cards = [...document.querySelectorAll('.clu-group')].slice(0, 4)
    expect(cards.map((c) => c.querySelectorAll('[role="switch"]').length)).toEqual([3, 2, 1, 2])
    const tints = [...document.querySelectorAll('.clu-sw-tile')].map((t) => t.getAttribute('data-tint'))
    expect(tints).toEqual(['blue', 'blue', 'blue', 'blue', 'blue', 'red', 'magenta', 'magenta'])
    for (const t of document.querySelectorAll('.clu-sw-tile')) {
      expect(t).toHaveAttribute('aria-hidden', 'true')
      expect(t.querySelector('svg')).not.toBeNull()
    }
    // Nothing for the design's switches Rio has no behavior for.
    for (const name of [/sound effects/i, /restore windows/i, /window dragging/i, /Shared Quotes/i, /theme data/i]) {
      expect(screen.queryByText(name)).toBeNull()
    }
  })
  it('Haptic feedback when reordering tabs is on by default and writes its global key', async () => {
    const { calls } = setup({ hash: '#advanced' })
    const haptic = screen.getByRole('switch', { name: 'Haptic feedback when reordering tabs' })
    expect(haptic).toHaveAttribute('aria-checked', 'true')
    fireEvent.click(haptic)
    await flush()
    expect(calls.at(-1)).toEqual({ key: 'tabs.reorderHaptic', scope: 'global', value: false })
    expect(screen.getByRole('switch', { name: 'Haptic feedback when reordering tabs' })).toHaveAttribute('aria-checked', 'false')
  })
  it.each([
    ['Haptic feedback when switching spaces', 'spaces.switchHaptic'],
    ['Swipe in the sidebar to switch spaces and open the Library', 'spaces.swipe'],
    ['Move the window by the top of a page', 'window.dragByPageTop'],
    ['Move the window by the sidebar’s empty space', 'window.dragBySidebar']
  ])('%s is on by default and writes its global key', async (name, key) => {
    const { calls } = setup({ hash: '#advanced' })
    expect(screen.getByRole('switch', { name })).toHaveAttribute('aria-checked', 'true')
    fireEvent.click(screen.getByRole('switch', { name }))
    await flush()
    expect(calls.at(-1)).toEqual({ key, scope: 'global', value: false })
  })
  it('Enable Picture in Picture when you leave a video tab is on by default and writes its global key', async () => {
    const { calls } = setup({ hash: '#advanced' })
    const pip = screen.getByRole('switch', { name: 'Enable Picture in Picture when you leave a video tab' })
    expect(pip).toHaveAttribute('aria-checked', 'true')
    fireEvent.click(pip)
    await flush()
    expect(calls.at(-1)).toEqual({ key: 'general.autoPictureInPicture', scope: 'global', value: false })
    expect(screen.getByRole('switch', { name: 'Enable Picture in Picture when you leave a video tab' })).toHaveAttribute('aria-checked', 'false')
  })
  it('Show full URL when Toolbar is enabled is off by default and writes its global key', async () => {
    const { calls } = setup({ hash: '#advanced' })
    const full = screen.getByRole('switch', { name: 'Show full URL when Toolbar is enabled' })
    expect(full).toHaveAttribute('aria-checked', 'false')
    fireEvent.click(full)
    await flush()
    expect(calls.at(-1)).toEqual({ key: 'toolbar.fullUrl', scope: 'global', value: true })
  })
  it('Enable Site tweaks on websites you visit is on by default and writes its global key', async () => {
    const { calls } = setup({ hash: '#advanced' })
    const tweaks = screen.getByRole('switch', { name: 'Enable Site tweaks on websites you visit' })
    expect(tweaks).toHaveAttribute('aria-checked', 'true')
    fireEvent.click(tweaks)
    await flush()
    expect(calls.at(-1)).toEqual({ key: 'tweaks.enabled', scope: 'global', value: false })
    expect(screen.getByRole('switch', { name: 'Enable Site tweaks on websites you visit' })).toHaveAttribute('aria-checked', 'false')
  })
  it('Memory: the sleep time writes its global key, and Choose Sites… opens Chromium’s Performance page', async () => {
    const { calls, stub } = setup({ hash: '#advanced' })
    const select = screen.getByRole('combobox', { name: 'Put unused tabs to sleep' })
    expect(select).toHaveValue('30')
    fireEvent.change(select, { target: { value: '0' } })
    await flush()
    expect(calls.at(-1)).toEqual({ key: 'memory.sleepAfterMinutes', scope: 'global', value: 0 })
    fireEvent.click(screen.getByRole('button', { name: 'Choose Sites…' }))
    expect(stub.calls).toContainEqual({ name: 'settings.openBrowser', payload: { page: 'performance' } })
  })
  it('Ads and trackers: the blocker, its two lists and the cookie banners write their global keys', async () => {
    const { calls } = setup({ hash: '#advanced' })
    const rows = [
      ['Block ads and trackers', 'blocking.enabled', true],
      ['Ads', 'blocking.ads', true],
      ['Trackers', 'blocking.trackers', true],
      ['Hide cookie banners', 'blocking.cookieBanners', false]
    ] as const
    for (const [name, , on] of rows) expect(screen.getByRole('switch', { name })).toHaveAttribute('aria-checked', String(on))
    for (const [name, key, on] of [...rows].reverse()) {
      fireEvent.click(screen.getByRole('switch', { name }))
      await flush()
      expect(calls.at(-1)).toEqual({ key, scope: 'global', value: !on })
    }
    // The whole is off now: its parts keep their values, dimmed.
    expect(screen.getByText('Off on every site.')).toBeInTheDocument()
    for (const [name, , on] of rows.slice(1)) {
      expect(screen.getByRole('switch', { name })).toBeDisabled()
      expect(screen.getByRole('switch', { name })).toHaveAttribute('aria-checked', String(!on))
    }
  })
  it('Short names: one typed with its address is added and removed again, and a bad one says why', async () => {
    const { calls } = setup({ hash: '#links' })
    const name = screen.getByRole('textbox', { name: 'Short name' })
    const address = screen.getByRole('textbox', { name: 'Address' })
    const add = screen.getByRole('button', { name: 'Add' })
    expect(add).toBeDisabled()
    fireEvent.change(name, { target: { value: 'two words' } })
    fireEvent.change(address, { target: { value: 'github.com' } })
    fireEvent.click(add)
    expect(screen.getByRole('alert')).toHaveTextContent('without spaces')
    fireEvent.change(name, { target: { value: 'GH' } })
    fireEvent.click(add)
    await flush()
    expect(screen.queryByRole('alert')).toBeNull()
    const written = calls.at(-1) as unknown as { value: { name: string; url: string }[] }
    expect(written).toMatchObject({ key: 'command.shortNames', value: [{ name: 'gh' }] })
    expect(new URL(written.value[0]?.url ?? '').host).toBe('github.com')
    expect(name).toHaveValue('')
    fireEvent.click(screen.getByRole('button', { name: 'Remove gh' }))
    await flush()
    expect(calls.at(-1)).toMatchObject({ key: 'command.shortNames', value: [] })
  })
  it('Filter lists: one picked, one typed, turned off and removed; a bad address says why', async () => {
    const { calls } = setup({ hash: '#advanced' })
    const section = within(screen.getByRole('region', { name: 'Filter lists' }))
    const known = KNOWN_LISTS[0]
    if (!known) throw new Error('no known list')
    fireEvent.change(section.getByRole('combobox', { name: 'Add a well-known list' }), { target: { value: known.url } })
    await flush()
    const first = { url: known.url, name: known.name, on: true }
    expect(calls.at(-1)).toEqual({ key: 'blocking.lists', scope: 'global', value: [first] })
    const address = section.getByRole('textbox', { name: 'Address of a list' })
    fireEvent.change(address, { target: { value: 'http://lists.test/a.txt' } })
    fireEvent.click(section.getByRole('button', { name: 'Add' }))
    expect(section.getByRole('alert')).toHaveTextContent('https address')
    fireEvent.change(address, { target: { value: 'lists.test/a.txt' } })
    fireEvent.click(section.getByRole('button', { name: 'Add' }))
    await flush()
    const second = { url: 'https://lists.test/a.txt', name: 'lists.test, a.txt', on: true }
    expect(calls.at(-1)).toMatchObject({ value: [first, second] })
    fireEvent.click(section.getByRole('switch', { name: known.name }))
    await flush()
    expect(calls.at(-1)).toMatchObject({ value: [{ ...first, on: false }, second] })
    expect(section.getByText('Off')).toBeInTheDocument()
    fireEvent.click(section.getByRole('button', { name: `Remove ${known.name}` }))
    await flush()
    expect(calls.at(-1)).toMatchObject({ value: [second] })
  })
  it('My filters: Save compiles the lines and stores them with their text, and names the lines Rio cannot use', async () => {
    const { calls } = setup({ hash: '#advanced' })
    const box = screen.getByRole('textbox', { name: 'My filters' })
    const save = screen.getByRole('button', { name: 'Save' })
    expect(box).toHaveValue('')
    expect(save).toBeDisabled()
    fireEvent.change(box, { target: { value: 'ads.test\n/regex/\na.test##.promo' } })
    expect(screen.getByText('2 filters in use. Rio can’t use line 2.')).toBeInTheDocument()
    fireEvent.click(save)
    await flush()
    expect(calls.at(-1)).toMatchObject({
      key: 'blocking.myFilters',
      scope: 'global',
      value: { text: 'ads.test\n/regex/\na.test##.promo', rules: [{ action: { type: 'block' }, condition: { requestDomains: ['ads.test'] } }], cosmetic: { domains: { 'a.test': ['.promo'] } } }
    })
    expect(box).toHaveValue('ads.test\n/regex/\na.test##.promo')
    expect(save).toBeDisabled()
    // ⌘Return saves as well; an empty box takes the setting away.
    fireEvent.change(box, { target: { value: '' } })
    fireEvent.keyDown(box, { key: 'Enter', metaKey: true })
    await flush()
    expect(calls.at(-1)).toEqual({ key: 'blocking.myFilters', scope: 'global', value: null })
    const before = calls.length
    fireEvent.change(box, { target: { value: 'a'.repeat(20_001) } })
    expect(screen.getByRole('alert')).toHaveTextContent('That’s more than 20,000 characters.')
    expect(save).toBeDisabled()
    fireEvent.keyDown(box, { key: 'Enter', metaKey: true })
    expect(calls).toHaveLength(before)
  })
  it('My filters: a save the browser refuses keeps what was typed', async () => {
    setup({ hash: '#advanced', reply: () => ({ ok: false, error: { code: 'rejected' } }) })
    const box = screen.getByRole('textbox', { name: 'My filters' })
    fireEvent.change(box, { target: { value: 'ads.test' } })
    fireEvent.click(screen.getByRole('button', { name: 'Save' }))
    await flush()
    expect(screen.getByRole('alert')).toHaveTextContent('Couldn’t save this setting.')
    expect(box).toHaveValue('ads.test')
    expect(screen.getByRole('button', { name: 'Save' })).toBeEnabled()
  })
  it('has the Default browser row and the import, and More Settings… opens Chromium’s settings', async () => {
    const { stub } = setup({ hash: '#advanced' })
    expect(screen.getByText('Default browser')).toBeInTheDocument()
    expect(screen.getByRole('heading', { name: 'Import' })).toBeInTheDocument()
    fireEvent.click(screen.getByRole('button', { name: 'More Settings…' }))
    await flush()
    expect(stub.calls.filter((c) => c.name === 'settings.openBrowser').map((c) => c.payload)).toEqual([{ page: 'root' }])
  })
  it('has the three buttons at the foot, in order, with Export Data at the right end', () => {
    setup({ hash: '#advanced' })
    const row = document.querySelector('.clu-sw-buttons') as HTMLElement
    expect(within(row).getAllByRole('button').map((b) => b.textContent)).toEqual(['More Settings…', 'Reset Translated-site Prompts', 'Export Data'])
    expect(within(row).getByRole('button', { name: 'Export Data' })).toHaveClass('clu-sw-buttons-end')
  })
  it('Reset Translated-site Prompts calls the reset and says so, or shows the failure', async () => {
    const { stub } = setup({ hash: '#advanced' })
    // The stub answers not-implemented first: the failure line.
    fireEvent.click(screen.getByRole('button', { name: 'Reset Translated-site Prompts' }))
    await flush()
    expect(stub.calls.filter((c) => c.name === 'settings.resetTranslatePrompts')).toHaveLength(1)
    expect(screen.getByRole('alert')).toHaveTextContent('The translate prompts could not be reset.')
    ;(stub.clu.settings as unknown as Record<string, () => Promise<IpcResult<null>>>).resetTranslatePrompts = async () => ({ ok: true, value: null })
    fireEvent.click(screen.getByRole('button', { name: 'Reset Translated-site Prompts' }))
    await flush()
    expect(document.querySelector('.clu-sw-buttons-note')).toHaveTextContent('Translate will offer again on every site.')
    expect(screen.queryByRole('alert')).toBeNull()
  })
  it('Export Data names the file it saved to Downloads, or shows the failure', async () => {
    const { stub } = setup({ hash: '#advanced' })
    fireEvent.click(screen.getByRole('button', { name: 'Export Data' }))
    await flush()
    expect(stub.calls.filter((c) => c.name === 'settings.exportData')).toHaveLength(1)
    expect(screen.getByRole('alert')).toHaveTextContent('The export could not be saved to Downloads.')
    ;(stub.clu.settings as unknown as Record<string, () => Promise<IpcResult<{ file: string }>>>).exportData = async () => ({ ok: true, value: { file: 'Rio Data Export (1).md' } })
    fireEvent.click(screen.getByRole('button', { name: 'Export Data' }))
    await flush()
    expect(document.querySelector('.clu-sw-buttons-note')).toHaveTextContent('Saved “Rio Data Export (1).md” to Downloads.')
  })
})

describe('Profiles', () => {
  it('lists saved profiles with their space counts and edits the picked one', async () => {
    const { calls } = setup({ hash: '#profiles', profiles: 2 })
    const list = screen.getByRole('listbox', { name: 'Your Profiles' })
    const options = within(list).getAllByRole('option')
    expect(options.map((o) => o.textContent)).toEqual(['Personal2 Spaces', 'WorkNot used'])
    expect(options[0]).toHaveAttribute('aria-selected', 'true')
    fireEvent.change(screen.getByRole('combobox', { name: 'Search engine' }), { target: { value: 'duckduckgo' } })
    await flush()
    expect(calls.at(-1)).toEqual({ key: 'search.engineId', scope: A, value: 'duckduckgo' })
    fireEvent.click(options[1] as HTMLElement)
    fireEvent.change(screen.getByRole('combobox', { name: 'Archive tabs after' }), { target: { value: '168' } })
    await flush()
    expect(calls.at(-1)).toEqual({ key: 'tabs.archiveAfterHours', scope: B, value: 168 })
    fireEvent.change(screen.getByRole('combobox', { name: 'Archive tabs after' }), { target: { value: '-1' } })
    await flush()
    expect(calls.at(-1)).toEqual({ key: 'tabs.archiveAfterHours', scope: B, value: -1 })
  })
  // Passwords landed on the first page of Chromium's settings; each link names its page now,
  // and the profile picked in the list, whose window the browser opens it in (clu_browser_pages.cc).
  it('opens the Chromium page each link names, for the picked profile', async () => {
    const { stub } = setup({ hash: '#profiles', profiles: 2 })
    const links = screen.getByRole('list', { name: 'Your data and settings' })
    const clickAll = () => {
      for (const b of within(links).getAllByRole('button')) fireEvent.click(b)
      fireEvent.click(screen.getByRole('button', { name: 'Search Settings…' }))
      fireEvent.click(screen.getByRole('button', { name: 'Downloads…' }))
    }
    expect(within(links).getAllByRole('button').map((b) => b.textContent)).toEqual(['Privacy and Security', 'Passwords', 'Credit Cards', 'Notifications', 'Clear Browsing Data'])
    const pages = ['privacy', 'passwords', 'payments', 'notifications', 'search', 'downloads']
    clickAll()
    await flush()
    expect(stub.calls.filter((c) => c.name === 'settings.openBrowser').map((c) => c.payload)).toEqual(pages.map((page) => ({ page, profileId: A })))
    // Clear Browsing Data is Rio's dialog, which clears archived tabs too, for the picked profile.
    expect(stub.calls.filter((c) => c.name === 'browsingData.open').map((c) => c.payload)).toEqual([{ profileId: A }])
    // Work, picked in the list: every link goes to Work's window, none to this window's profile.
    stub.calls.length = 0
    fireEvent.click(within(screen.getByRole('listbox', { name: 'Your Profiles' })).getAllByRole('option')[1] as HTMLElement)
    clickAll()
    await flush()
    expect(stub.calls.filter((c) => c.name === 'settings.openBrowser').map((c) => c.payload)).toEqual(pages.map((page) => ({ page, profileId: B })))
    expect(stub.calls.filter((c) => c.name === 'browsingData.open').map((c) => c.payload)).toEqual([{ profileId: B }])
    expect(screen.queryByRole('alert')).toBeNull()
  })
  it('says why a profile no space uses opens no page', async () => {
    const { stub } = setup({ hash: '#profiles', profiles: 2 })
    ;(stub.clu.settings as unknown as Record<string, (p: unknown) => Promise<IpcResult<unknown>>>).openBrowser = async (p) => {
      stub.calls.push({ name: 'settings.openBrowser', payload: p })
      return { ok: false, error: { code: 'rejected', reason: 'no-space' } }
    }
    fireEvent.click(within(screen.getByRole('listbox', { name: 'Your Profiles' })).getAllByRole('option')[1] as HTMLElement)
    fireEvent.click(screen.getByRole('button', { name: 'Passwords' }))
    await flush()
    expect(stub.calls.filter((c) => c.name === 'settings.openBrowser').map((c) => c.payload)).toEqual([{ page: 'passwords', profileId: B }])
    expect(screen.getByRole('alert')).toHaveTextContent('Work isn’t used by any Space, so Rio has no window to open its pages in.')
  })
  it('the list bar adds a profile and picks it, renames the picked one, and removes only an unused one', async () => {
    const { stub, push } = setup({ hash: '#profiles', profiles: 2 })
    ;(stub.clu.profiles as unknown as Record<string, (p: unknown) => Promise<IpcResult<unknown>>>).create = async (p) => {
      stub.calls.push({ name: 'profiles.create', payload: p })
      return { ok: true, value: { profileId: B } }
    }
    ;(stub.clu.profiles as unknown as Record<string, (p: unknown) => Promise<IpcResult<unknown>>>).rename = async (p) => {
      stub.calls.push({ name: 'profiles.rename', payload: p })
      return { ok: true, value: null }
    }
    ;(stub.clu.profiles as unknown as Record<string, (p: unknown) => Promise<IpcResult<unknown>>>).delete = async (p) => {
      stub.calls.push({ name: 'profiles.delete', payload: p })
      return { ok: false, error: { code: 'rejected' } }
    }
    // The default profile, used by two spaces, cannot be removed.
    expect(screen.getByRole('button', { name: 'Remove' })).toBeDisabled()
    fireEvent.click(screen.getByRole('button', { name: 'Add' }))
    await flush()
    push()
    expect(stub.calls.find((c) => c.name === 'profiles.create')?.payload).toEqual({ name: 'New Profile' })
    expect(within(screen.getByRole('listbox', { name: 'Your Profiles' })).getByRole('option', { selected: true })).toHaveTextContent('Work')
    fireEvent.click(screen.getByRole('button', { name: 'Rename' }))
    const field = screen.getByRole('textbox', { name: 'New name for Work' })
    fireEvent.change(field, { target: { value: '  Clients  ' } })
    fireEvent.keyDown(field, { key: 'Enter' })
    await flush()
    expect(stub.calls.find((c) => c.name === 'profiles.rename')?.payload).toEqual({ profileId: B, name: 'Clients' })
    fireEvent.click(screen.getByRole('button', { name: 'Remove' }))
    await flush()
    expect(stub.calls.find((c) => c.name === 'profiles.delete')?.payload).toEqual({ profileId: B })
    expect(screen.getByRole('alert')).toHaveTextContent('The profile could not be changed.')
  })
  it('the intro ends in a Learn more. link, which asks the browser for Rio’s spaces and profiles page', async () => {
    const { stub } = setup({ hash: '#profiles' })
    const link = screen.getByRole('link', { name: 'Learn more.' })
    expect(link).toHaveAttribute('href', 'https://riobrowser.app/blog/spaces-and-profiles')
    expect(link.closest('.clu-sw-intro')?.textContent).toBe('Profiles help keep your data separate across Spaces, like history, logins, cookies, and extensions. You can use any Profile across one or more Spaces. Learn more.')
    expect(fireEvent.click(link)).toBe(false)
    await flush()
    expect(stub.calls.filter((c) => c.name === 'settings.openProfilesHelp')).toHaveLength(1)
  })
  it('a refused Learn more. says so instead of doing nothing, and a later open clears it', async () => {
    const { stub } = setup({ hash: '#profiles' })
    let reply: IpcResult<null> = { ok: false, error: { code: 'rejected', reason: 'blocked-url' } } as IpcResult<null>
    ;(stub.clu.settings as unknown as Record<string, () => Promise<IpcResult<null>>>).openProfilesHelp = async () => {
      stub.calls.push({ name: 'settings.openProfilesHelp', payload: undefined })
      return reply
    }
    fireEvent.click(screen.getByRole('link', { name: 'Learn more.' }))
    await flush()
    expect(screen.getByRole('alert')).toHaveTextContent('Rio’s page about Profiles could not be opened.')
    reply = { ok: true, value: null }
    fireEvent.click(screen.getByRole('link', { name: 'Learn more.' }))
    await flush()
    expect(screen.queryByRole('alert')).toBeNull()
  })
  it('counts spaces per profile and skips private spaces and junk rows', () => {
    const s = { ...defaultState(), profiles: { [A]: defaultProfileState({ id: A, name: 'A', isDefault: true, ephemeral: false }), [B]: defaultProfileState({ id: B, name: 'B', isDefault: false, ephemeral: false }) } }
    const sp = (id: string, profileId: string, ephemeral = false) => defaultSpaceState({ id, name: id, icon: { kind: 'letter', value: 'x' } as never, color: 'blue' as never, profileId, ephemeral })
    expect(spaceCounts({ ...s, spaces: { [S1]: sp(S1, A), [S2]: sp(S2, A, true), junk: null as never } })).toEqual({ [A]: '1 Space', [B]: 'Not used' })
  })
})

describe('New features (beta) and Links', () => {
  it('lists the six AI features, each with a switch for its global key, on by default', async () => {
    const { calls } = setup({ hash: '#ai' })
    expect(document.querySelector('.clu-sw-hero')).toHaveAttribute('aria-hidden', 'true')
    const switches = within(screen.getByRole('list', { name: 'AI features' })).getAllByRole('switch')
    expect(switches.map((s) => s.getAttribute('aria-label'))).toEqual(['Tidy Tabs', 'Instant Links', 'Hover Previews', 'Tidy Titles', 'Tidy Downloads', 'Ask in the Command Bar'])
    expect(switches.every((s) => s.getAttribute('aria-checked') === 'true')).toBe(true)
    fireEvent.click(screen.getByRole('switch', { name: 'Tidy Tabs' }))
    await flush()
    expect(calls.at(-1)).toEqual({ key: 'ai.tidyTabs', scope: 'global', value: false })
    expect(screen.getByRole('switch', { name: 'Tidy Tabs' })).toHaveAttribute('aria-checked', 'false')
  })
  it('draws the broom inside Tidy Tabs’ line and the two links, each opening the tab that goes with it', async () => {
    setup({ hash: '#ai' })
    const line = (key: string) => document.querySelector(`[data-feature="${key}"] .clu-sw-feature-line`) as HTMLElement
    const broom = within(line('ai.tidyTabs')).getByRole('img', { name: 'broom' })
    expect(broom.tagName.toLowerCase()).toBe('svg')
    expect(line('ai.tidyTabs').textContent).toBe('Press the  icon to let your sidebar sort itself into groups whenever you have more than six Today tabs.')
    // Instant Links: the link on a line of its own under the text. Hover Previews: inside the text.
    const instant = within(line('ai.instantLinks')).getByRole('link', { name: 'Pick the search engine in Profiles.' })
    expect(instant).toHaveAttribute('data-under', 'true')
    const peek = within(line('ai.hoverPreviews')).getByRole('link', { name: 'Peek' })
    expect(peek).not.toHaveAttribute('data-under')
    expect(line('ai.hoverPreviews').textContent).toBe('Hold Shift over a link for a moment to see the page in Peek, with a short summary, before you open it.')
    expect(screen.getByRole('list', { name: 'AI features' }).querySelectorAll('.clu-sw-feature-link')).toHaveLength(2)
    await act(async () => {
      fireEvent.click(instant)
      // jsdom fires hashchange as a task.
      await new Promise((r) => setTimeout(r, 0))
    })
    expect(screen.getByRole('tab', { name: 'Profiles' })).toHaveAttribute('aria-selected', 'true')
    fireEvent.click(screen.getByRole('tab', { name: 'New features (beta)' }))
    await act(async () => {
      fireEvent.click(screen.getByRole('link', { name: 'Peek' }))
      // jsdom fires hashchange as a task.
      await new Promise((r) => setTimeout(r, 0))
    })
    expect(screen.getByRole('tab', { name: 'Links' })).toHaveAttribute('aria-selected', 'true')
  })
  it('reads a stored off switch, and junk as the default', () => {
    setup({ hash: '#ai', settings: { global: { 'ai.askRow': false, 'ai.tidyTitles': 'junk' }, byProfile: {} } })
    expect(screen.getByRole('switch', { name: 'Ask in the Command Bar' })).toHaveAttribute('aria-checked', 'false')
    expect(screen.getByRole('switch', { name: 'Tidy Titles' })).toHaveAttribute('aria-checked', 'true')
  })
  describe('always-allowed apps', () => {
    const claude = { teamId: 'Q6L2SF6YDW', bundleId: 'com.anthropic.claudefordesktop', name: 'Claude' }
    const terminal = { teamId: 'apple', bundleId: 'com.apple.Terminal', name: 'Terminal' }

    it('shows no list until an app is always allowed', () => {
      setup({ hash: '#agents' })
      expect(screen.queryByRole('heading', { name: 'Always allowed' })).toBeNull()
      expect(screen.queryByRole('list', { name: 'Always allowed' })).toBeNull()
    })

    it('lists every app per space, with the agent switch off too, and Remove names the row it removes', async () => {
      const { stub } = setup({ hash: '#agents', alwaysAllowed: [{ ...terminal, spaceId: S2 }, { ...claude, spaceId: S2 }, { ...claude, spaceId: S1 }] })
      expect(screen.getByRole('switch', { name: 'Let agents use Rio' })).toHaveAttribute('aria-checked', 'false')
      const list = screen.getByRole('list', { name: 'Always allowed' })
      expect(within(list).getAllByRole('listitem').map((r) => r.textContent)).toEqual(['ClaudeHomeRemove', 'ClaudeReadRemove', 'TerminalReadRemove'])
      fireEvent.click(within(list).getByRole('button', { name: 'Remove Claude from Read' }))
      await flush()
      expect(stub.calls.filter((c) => c.name === 'agent.removeAlways').map((c) => c.payload)).toEqual([{ teamId: claude.teamId, bundleId: claude.bundleId, spaceId: S2 }])
    })

    it('says so when Remove fails', async () => {
      const { stub } = setup({ hash: '#agents', alwaysAllowed: [{ ...claude, spaceId: S1 }] })
      ;(stub.clu.agent as unknown as { removeAlways: () => Promise<IpcResult<null>> }).removeAlways = async () => ({ ok: false, error: { code: 'not-found' } })
      fireEvent.click(screen.getByRole('button', { name: 'Remove Claude from Home' }))
      await flush()
      expect(screen.getByRole('alert')).toBeInTheDocument()
    })
  })

  it('lists the 7 shipped Beta features under a Beta heading, each with art and a switch for its global key, off by default', async () => {
    const { calls } = setup({ hash: '#ai' })
    expect(screen.getByRole('heading', { name: 'Beta' })).toBeInTheDocument()
    const beta = screen.getByRole('list', { name: 'Beta' })
    const switches = within(beta).getAllByRole('switch')
    expect(switches.map((s) => s.getAttribute('aria-label'))).toEqual([
      'Let agents use Rio', 'Command bar from the notch', 'Rio in the menu bar', 'Shortcuts and Siri', 'Send to Rio', 'Reader in Peek', 'Search the Library'
    ])
    expect(switches.every((s) => s.getAttribute('aria-checked') === 'false')).toBe(true)
    // The agent switch names what agents may do in a tab, not only read it.
    expect(beta.querySelector('[data-feature="beta.agentControl"] .clu-sw-feature-line')?.textContent).toMatch(/click, type, take screenshots/)
    expect(within(beta).getByRole('link', { name: 'Set agents up in Agents.' })).toHaveAttribute('href', '#agents')
    expect(BETA_FEATURES.map((f) => f.key)).toEqual(BETA_KEYS)
    expect(SHIPPED_BETA_FEATURES.map((f) => f.key)).toEqual(SHIP_KEYS)
    for (const row of beta.querySelectorAll('[data-feature]')) {
      expect(row.querySelector('.clu-sw-feature-art svg')).toHaveAttribute('viewBox', '0 0 94 62')
      expect(row.querySelector('.clu-sw-feature-line')?.textContent).not.toMatch(/[\u2013\u2014]/)
    }
    fireEvent.click(screen.getByRole('switch', { name: 'Reader in Peek' }))
    await flush()
    expect(calls.at(-1)).toEqual({ key: 'beta.peekReader', scope: 'global', value: true })
    expect(screen.getByRole('switch', { name: 'Reader in Peek' })).toHaveAttribute('aria-checked', 'true')
  })
  it('reads a stored on Beta switch, and junk as off', () => {
    setup({ hash: '#ai', settings: { global: { 'beta.menuBarExtra': true, 'beta.librarySearch': 'junk' }, byProfile: {} } })
    expect(screen.getByRole('switch', { name: 'Rio in the menu bar' })).toHaveAttribute('aria-checked', 'true')
    expect(screen.getByRole('switch', { name: 'Search the Library' })).toHaveAttribute('aria-checked', 'false')
  })
  it('a held feature has no row, and its key reads off even when stored on', () => {
    const stored = Object.fromEntries(HELD_KEYS.map((k) => [k, true]))
    setup({ hash: '#ai', settings: { global: stored, byProfile: {} } })
    for (const key of HELD_KEYS) {
      expect(document.querySelector(`[data-feature="${key}"]`)).toBeNull()
      expect(settingDef(key)?.held).toBe(true)
      expect(readSetting(key, true)).toBe(false)
    }
    for (const name of ['Now playing in the notch', 'Tabs in Spotlight', 'Spaces for Focus modes', 'Skills in the command bar', 'Privacy per space', 'Ask this page']) {
      expect(screen.queryByRole('switch', { name })).toBeNull()
    }
    for (const key of SHIP_KEYS) {
      expect(settingDef(key)?.held).toBeUndefined()
      expect(readSetting(key, undefined)).toBe(false)
      expect(readSetting(key, true)).toBe(true)
    }
  })
  it('the notch row names the chord the browser registers, and follows a change in Shortcuts', async () => {
    const line = () => document.querySelector('[data-feature="beta.notchCommandBar"] .clu-sw-feature-line')?.textContent
    const { stub } = setup({ hash: '#ai' })
    expect(line()).toBe('Press Command, Shift, Option and N in any app to open the command bar from the top of the screen.')
    const state = (custom: Json) => ({ ...defaultState(), rev: 2, settings: { global: { 'shortcuts.custom': custom }, byProfile: {} } })
    act(() => stub.push({ kind: 'snapshot', rev: 2, state: state({ 'notch.commandBar': 'Ctrl+Option+K' }) }))
    expect(line()).toMatch(/^Press Control, Option and K in any app/)
    act(() => stub.push({ kind: 'snapshot', rev: 3, state: { ...state({ 'notch.commandBar': null }), rev: 3 } }))
    expect(line()).toMatch(/^Give it a key in Shortcuts/)
  })
  it('opens with the master card: Turn Off All turns every feature off, then Enable All turns them on', async () => {
    const { calls } = setup({ hash: '#ai' })
    const features = ['ai.tidyTabs', 'ai.instantLinks', 'ai.hoverPreviews', 'ai.tidyTitles', 'ai.tidyDownloads', 'ai.askRow']
    const card = document.querySelector('.clu-sw-ai-master') as HTMLElement
    expect(card.nextElementSibling).toHaveAccessibleName('AI features')
    expect(within(card).getByText('Enable AI Features')).toBeInTheDocument()
    fireEvent.click(within(card).getByRole('button', { name: 'Turn Off All' }))
    await flush()
    expect(calls.map((c) => [c.key, c.value])).toEqual(features.map((k) => [k, false]))
    expect(screen.getAllByRole('switch').slice(1).every((s) => s.getAttribute('aria-checked') === 'false')).toBe(true)
    fireEvent.click(within(card).getByRole('button', { name: 'Enable All' }))
    await flush()
    expect(calls.slice(6).map((c) => [c.key, c.value])).toEqual(features.map((k) => [k, true]))
    expect(within(card).getByRole('button', { name: 'Turn Off All' })).toBeInTheDocument()
  })
  it('one feature still on keeps Turn Off All; the future-features switch is on by default and saves ai.autoEnable', async () => {
    const off = { 'ai.tidyTabs': false, 'ai.instantLinks': false, 'ai.hoverPreviews': false, 'ai.tidyTitles': false, 'ai.tidyDownloads': false }
    const { calls } = setup({ hash: '#ai', settings: { global: off, byProfile: {} } })
    expect(screen.getByRole('button', { name: 'Turn Off All' })).toBeInTheDocument()
    const auto = screen.getByRole('switch', { name: 'Automatically enable future features' })
    expect(auto).toHaveAttribute('aria-checked', 'true')
    fireEvent.click(auto)
    await flush()
    expect(calls).toEqual([{ key: 'ai.autoEnable', scope: 'global', value: false }])
  })
  it('a refused master write says so on the card', async () => {
    setup({ hash: '#ai', reply: (c) => (c.key === 'ai.askRow' ? { ok: false, error: { code: 'rejected' } } : { ok: true, value: null }) })
    fireEvent.click(screen.getByRole('button', { name: 'Turn Off All' }))
    await flush()
    expect(within(document.querySelector('.clu-sw-ai-master') as HTMLElement).getByRole('alert')).toHaveTextContent('Couldn’t save this setting. Try again.')
  })
  it('the Links switches save their keys', async () => {
    const { calls } = setup({ hash: '#links' })
    expect(document.querySelector('.clu-sw-hero')).toHaveAttribute('aria-hidden', 'true')
    expect(screen.getByText('Note: This only affects Favorites and Pinned tabs').tagName).toBe('EM')
    for (const name of ['Links from other apps open in a Mini window', 'Open a Peek when clicking links with Shift held', 'Open a Peek when clicking links to other sites']) fireEvent.click(screen.getByRole('switch', { name }))
    await flush()
    expect(calls.map((c) => [c.key, c.value])).toEqual([
      ['links.miniFromOtherApps', false],
      ['links.peekOnShiftClick', false],
      ['links.peekOtherSites', false]
    ])
  })
})

describe('Shortcuts', () => {
  const field = (title: string) => screen.getByRole('button', { name: new RegExp(`^${title.replace(/[.*+?^${}()|[\]\\]/g, '\\$&')}: `) })
  const press = (init: KeyboardEventInit) => act(() => void window.dispatchEvent(new KeyboardEvent('keydown', { bubbles: true, cancelable: true, ...init })))

  it('lists every command once, sorted, with its keys or ---', () => {
    setup({ hash: '#shortcuts' })
    expect(field('Close Tab')).toHaveTextContent('⌘W')
    expect(field('Browser Settings')).toHaveTextContent('---')
    const ids = shortcutRows().map((e) => e.id)
    expect(new Set(ids).size).toBe(ids.length)
  })
  it('searches names, aliases and keys typed as symbols or words', () => {
    const close = commandEntry('tabs.close')
    if (!close) throw new Error('tabs.close missing')
    for (const q of ['close tab', 'CLOSE', '⌘W', 'cmd w', 'Cmd+W', 'command w']) expect(matchesQuery(close, q), q).toBe(true)
    for (const q of ['⌘Q', 'shift cmd w', 'zzz']) expect(matchesQuery(close, q), q).toBe(false)
    setup({ hash: '#shortcuts' })
    expect(screen.getByRole('searchbox', { name: 'Search shortcuts' })).toHaveAttribute('placeholder', 'Type a feature name or shortcut…')
    fireEvent.change(screen.getByRole('searchbox', { name: 'Search shortcuts' }), { target: { value: 'zzz' } })
    expect(screen.getByText('No action matches “zzz”.')).toBeInTheDocument()
  })
  it('records a new shortcut: the next key with a modifier saves it, and the row moves to Custom Shortcuts', async () => {
    const { calls } = setup({ hash: '#shortcuts' })
    fireEvent.click(field('Close Tab'))
    expect(field('Close Tab')).toHaveTextContent('Type shortcut')
    press({ code: 'KeyE', key: 'e', metaKey: true, ctrlKey: true })
    await flush()
    expect(calls.at(-1)).toEqual({ key: 'shortcuts.custom', scope: 'global', value: { 'tabs.close': 'Cmd+Ctrl+E' } })
    expect(field('Close Tab')).toHaveTextContent('⌃⌘E')
    expect(within(screen.getByRole('list', { name: 'Custom shortcuts' })).getByText('Close Tab')).toBeInTheDocument()
  })
  it('Esc cancels, Backspace leaves the command no key, and a lone modifier keeps recording', async () => {
    const { calls } = setup({ hash: '#shortcuts' })
    fireEvent.click(field('Close Tab'))
    press({ code: 'MetaLeft', key: 'Meta', metaKey: true })
    expect(field('Close Tab')).toHaveTextContent('Type shortcut')
    press({ code: 'Escape', key: 'Escape' })
    expect(field('Close Tab')).toHaveTextContent('⌘W')
    expect(calls).toEqual([])
    fireEvent.click(field('Close Tab'))
    press({ code: 'Backspace', key: 'Backspace' })
    await flush()
    expect(calls.at(-1)?.value).toEqual({ 'tabs.close': null })
    expect(field('Close Tab')).toHaveTextContent('---')
  })
  it('refuses keys macOS keeps and keys without Cmd, Ctrl or Option, saying why', () => {
    const { calls } = setup({ hash: '#shortcuts' })
    fireEvent.click(field('Close Tab'))
    press({ code: 'KeyQ', key: 'q', metaKey: true })
    expect(screen.getByRole('alert')).toHaveTextContent('macOS keeps ⌘Q for itself.')
    fireEvent.click(field('Close Tab'))
    press({ code: 'KeyK', key: 'K', shiftKey: true })
    expect(screen.getByRole('alert')).toHaveTextContent('Use ⌘, ⌃ or ⌥ with the key.')
    expect(calls).toEqual([])
  })
  it('names a conflict, and Replace gives the key to this command in one write', async () => {
    const { calls } = setup({ hash: '#shortcuts' })
    fireEvent.click(field('Close Tab'))
    press({ code: 'KeyY', key: 'y', metaKey: true })
    expect(screen.getByRole('alert')).toHaveTextContent('⌘Y is used by Show History.')
    expect(calls).toEqual([])
    fireEvent.click(screen.getByRole('button', { name: 'Replace' }))
    await flush()
    expect(calls.at(-1)?.value).toEqual({ 'tabs.close': 'Cmd+Y' })
    // History lost its key to the custom one.
    expect(field('Show History')).toHaveTextContent('---')
    expect(field('Close Tab')).toHaveTextContent('⌘Y')
  })
  it('has no notch chord row while its switch is off', () => {
    setup({ hash: '#shortcuts' })
    expect(screen.queryByText('Command Bar from the Notch')).toBeNull()
  })
  it('lists the notch chord while its switch is on, records it, and refuses a key a command uses', async () => {
    const { calls } = setup({ hash: '#shortcuts', settings: { global: { 'beta.notchCommandBar': true }, byProfile: {} } })
    expect(field('Command Bar from the Notch')).toHaveTextContent('⌥⇧⌘N')
    fireEvent.click(field('Command Bar from the Notch'))
    // Cmd+Option+N is New Mini Window: named, and no Replace.
    press({ code: 'KeyN', key: 'n', metaKey: true, altKey: true })
    expect(screen.getByRole('alert')).toHaveTextContent('⌥⌘N is used by New Mini Window.')
    expect(screen.queryByRole('button', { name: 'Replace' })).toBeNull()
    expect(calls).toEqual([])
    fireEvent.click(field('Command Bar from the Notch'))
    press({ code: 'KeyK', key: 'k', ctrlKey: true, altKey: true })
    await flush()
    expect(calls.at(-1)?.value).toEqual({ 'notch.commandBar': 'Ctrl+Option+K' })
    fireEvent.click(field('Command Bar from the Notch'))
    press({ code: 'Backspace', key: 'Backspace' })
    await flush()
    expect(calls.at(-1)?.value).toEqual({ 'notch.commandBar': null })
  })
  describe('pinned tabs and favorites', () => {
    const tab = (id: string, title: string, section: 'favorite' | 'pinned' | 'today', url: string) =>
      defaultTabState({ id, profileId: A, spaceId: section === 'favorite' ? null : S1, section, url, title })
    const state = (): Partial<CluState> => ({
      spaceOrder: [S1],
      spaces: { [S1]: { ...defaultSpaceState({ id: S1, name: 'Home', icon: { kind: 'letter', value: 'H' } as never, color: 'blue' as never, profileId: A, ephemeral: false }), pinned: [{ kind: 'folder', id: 'f1' }] } },
      folders: { f1: { id: 'f1', spaceId: S1, name: 'Work', icon: null, collapsed: true, children: [{ kind: 'tab', id: 't2' }] } },
      favorites: { [A]: ['t1'] },
      tabs: { t1: tab('t1', 'Mail', 'favorite', 'https://mail.example/'), t2: tab('t2', 'Board', 'pinned', 'https://board.example/x'), t3: tab('t3', 'Today', 'today', 'https://today.example/') }
    })
    const custom = (value: Json) => ({ global: { 'shortcuts.custom': value }, byProfile: {} })

    it('have rows of their own, a folder\'s included, and record a key', async () => {
      const { calls } = setup({ hash: '#shortcuts', state: state() })
      expect(within(screen.getByRole('list', { name: 'Favorites' })).getAllByRole('listitem')).toHaveLength(1)
      expect(within(screen.getByRole('list', { name: 'Pinned Tabs' })).getByText('Home · board.example')).toBeInTheDocument()
      expect(screen.queryByRole('list', { name: 'Other Tabs' })).toBeNull()
      fireEvent.click(field('Board'))
      press({ code: 'KeyE', key: 'e', metaKey: true, ctrlKey: true })
      await flush()
      expect(calls.at(-1)?.value).toEqual({ 'tab:t2': 'Cmd+Ctrl+E' })
      expect(field('Board')).toHaveTextContent('⌃⌘E')
      fireEvent.click(screen.getByRole('button', { name: 'Remove the shortcut of Board' }))
      await flush()
      expect(calls.at(-1)?.value).toEqual({})
    })
    it('name a conflict with a command and with each other, and Replace leaves the other row no entry', async () => {
      const { calls } = setup({ hash: '#shortcuts', state: { ...state(), settings: custom({ 'tab:t1': 'Cmd+Ctrl+E' }) } })
      fireEvent.click(field('Board'))
      press({ code: 'KeyY', key: 'y', metaKey: true })
      expect(screen.getByRole('alert')).toHaveTextContent('⌘Y is used by Show History.')
      fireEvent.click(field('Board'))
      press({ code: 'KeyE', key: 'e', metaKey: true, ctrlKey: true })
      expect(screen.getByRole('alert')).toHaveTextContent('⌃⌘E is used by Mail.')
      fireEvent.click(screen.getByRole('button', { name: 'Replace' }))
      await flush()
      expect(calls.at(-1)?.value).toEqual({ 'tab:t2': 'Cmd+Ctrl+E' })
    })
    it('of another profile are read when it is picked, and take a key', async () => {
      const { stub, calls } = setup({
        hash: '#shortcuts', profiles: 2, state: state(),
        overrides: { 'settings.readProfileTabs': () => ({ tabs: [{ id: 'w1', title: 'Invoices', url: 'https://bill.example/' }, { id: 'w2', title: '', url: 'https://plan.example/', spaceId: S1 }] }) }
      })
      fireEvent.change(screen.getByRole('combobox', { name: 'Profile whose tabs are listed' }), { target: { value: B } })
      await flush()
      expect(stub.calls.find((c) => c.name === 'settings.readProfileTabs')?.payload).toEqual({ profileId: B })
      expect(screen.queryByText('Mail')).toBeNull()
      expect(within(screen.getByRole('list', { name: 'Pinned Tabs' })).getByText('Home · plan.example')).toBeInTheDocument()
      fireEvent.click(field('Invoices'))
      press({ code: 'KeyE', key: 'e', metaKey: true, ctrlKey: true })
      await flush()
      expect(calls.at(-1)?.value).toEqual({ 'tab:w1': 'Cmd+Ctrl+E' })
      fireEvent.change(screen.getByRole('combobox', { name: 'Profile whose tabs are listed' }), { target: { value: A } })
      expect(screen.getByRole('list', { name: 'Favorites' })).toHaveTextContent('Mail')
    })
    it('show no profile picker with one profile', () => {
      setup({ hash: '#shortcuts', state: state() })
      expect(screen.queryByRole('combobox', { name: 'Profile whose tabs are listed' })).toBeNull()
    })
    it('keep a row while a key is left on a tab that is gone, so it can be removed', () => {
      setup({ hash: '#shortcuts', state: { ...state(), settings: custom({ 'tab:gone': 'Cmd+Ctrl+E', 'tab:t3': 'Cmd+Ctrl+U' }) } })
      const other = within(screen.getByRole('list', { name: 'Other Tabs' }))
      expect(other.getByText('Removed, or in another profile')).toBeInTheDocument()
      expect(other.getByText('today.example')).toBeInTheDocument()
    })
  })
  it('Replace takes a key from another custom entry by clearing it', async () => {
    const { calls } = setup({ hash: '#shortcuts', settings: { global: { 'shortcuts.custom': { 'history.open': 'Cmd+Ctrl+E' } }, byProfile: {} } })
    fireEvent.click(field('Close Tab'))
    press({ code: 'KeyE', key: 'e', metaKey: true, ctrlKey: true })
    fireEvent.click(screen.getByRole('button', { name: 'Replace' }))
    await flush()
    expect(calls.at(-1)?.value).toEqual({ 'history.open': null, 'tabs.close': 'Cmd+Ctrl+E' })
  })
  it('typing a command’s own key restores it, a row resets alone, and Reset All asks first', async () => {
    const { calls } = setup({ hash: '#shortcuts', settings: { global: { 'shortcuts.custom': { 'tabs.close': 'Cmd+Ctrl+E', 'history.open': null } }, byProfile: {} } })
    fireEvent.click(field('Close Tab'))
    press({ code: 'KeyW', key: 'w', metaKey: true })
    await flush()
    expect(calls.at(-1)?.value).toEqual({ 'history.open': null })
    fireEvent.click(screen.getByRole('button', { name: 'Reset Show History to ⌘Y' }))
    await flush()
    expect(calls.at(-1)?.value).toEqual({})
    expect(screen.getByRole('button', { name: 'Reset All Shortcuts' })).toBeDisabled()
  })
  it('Reset All Shortcuts clears every change after the confirm', async () => {
    const { calls } = setup({ hash: '#shortcuts', settings: { global: { 'shortcuts.custom': { 'tabs.close': 'Cmd+Ctrl+E' } }, byProfile: {} } })
    fireEvent.click(screen.getByRole('button', { name: 'Reset All Shortcuts' }))
    const dialog = screen.getByRole('dialog', { name: 'Reset all shortcuts?' })
    fireEvent.click(within(dialog).getByRole('button', { name: 'Cancel' }))
    expect(calls).toEqual([])
    fireEvent.click(screen.getByRole('button', { name: 'Reset All Shortcuts' }))
    fireEvent.click(within(screen.getByRole('dialog')).getByRole('button', { name: 'Reset All' }))
    await flush()
    expect(calls.at(-1)?.value).toEqual({})
    expect(field('Close Tab')).toHaveTextContent('⌘W')
  })
  it('The … beside Reset All Shortcuts picks whether websites or Rio get a shortcut first', async () => {
    const { calls } = setup({ hash: '#shortcuts' })
    expect(screen.getByText(/choose whether Rio or a website takes priority/)).toBeInTheDocument()
    fireEvent.click(screen.getByRole('button', { name: 'More' }))
    const menu = screen.getByRole('menu', { name: 'Shortcut priority' })
    expect(within(menu).getByRole('menuitemradio', { name: 'Websites Take Priority' })).toHaveAttribute('aria-checked', 'true')
    expect(within(menu).getByRole('menuitemradio', { name: 'Websites Take Priority' })).toHaveFocus()
    fireEvent.keyDown(menu, { key: 'ArrowDown' })
    expect(within(menu).getByRole('menuitemradio', { name: 'Rio Takes Priority' })).toHaveFocus()
    fireEvent.click(within(menu).getByRole('menuitemradio', { name: 'Rio Takes Priority' }))
    await flush()
    expect(calls.at(-1)).toEqual({ key: 'shortcuts.priority', scope: 'global', value: 'browser' })
    expect(screen.queryByRole('menu')).toBeNull()
    fireEvent.click(screen.getByRole('button', { name: 'More' }))
    fireEvent.keyDown(screen.getByRole('menu'), { key: 'Escape' })
    expect(screen.queryByRole('menu')).toBeNull()
  })
  it('The menu checks Rio when the setting says so, and a click outside closes it', () => {
    setup({ hash: '#shortcuts', settings: { global: { 'shortcuts.priority': 'browser' }, byProfile: {} } })
    fireEvent.click(screen.getByRole('button', { name: 'More' }))
    expect(screen.getByRole('menuitemradio', { name: 'Rio Takes Priority' })).toHaveAttribute('aria-checked', 'true')
    fireEvent.pointerDown(document.body)
    expect(screen.queryByRole('menu')).toBeNull()
  })
  it('Start with the basics opens the essential shortcuts with the user’s keys, and Done closes them', () => {
    for (const id of ESSENTIAL_SHORTCUTS) expect(commandEntry(id)?.accelerator, id).toBeTruthy()
    setup({ hash: '#shortcuts', settings: { global: { 'shortcuts.custom': { 'tabs.close': 'Cmd+Ctrl+E' } }, byProfile: {} } })
    expect(screen.getByText('Start with the basics')).toBeInTheDocument()
    fireEvent.click(screen.getByRole('button', { name: 'Learn the Essential Shortcuts' }))
    const list = within(screen.getByRole('dialog', { name: 'Essential Shortcuts' })).getByRole('list', { name: 'Essential shortcuts' })
    const rows = within(list).getAllByRole('listitem')
    expect(rows).toHaveLength(ESSENTIAL_SHORTCUTS.length)
    expect(rows[0]).toHaveTextContent('New Tab⌘T')
    expect(rows[2]).toHaveTextContent('Close Tab⌃⌘E')
    fireEvent.click(screen.getByRole('button', { name: 'Done' }))
    expect(screen.queryByRole('dialog')).toBeNull()
  })
})

describe('Containers', () => {
  const C = '00000000-0000-4000-8000-00070000000a'
  const setupContainers = async () => {
    const { stub } = setup({ hash: '#profiles', profiles: 2 })
    const base = defaultState()
    const profiles = { [A]: defaultProfileState({ id: A, name: 'Personal', isDefault: true, ephemeral: false }) }
    const spaces = { [S1]: defaultSpaceState({ id: S1, name: 'Home', icon: { kind: 'letter', value: 'H' } as never, color: 'blue' as never, profileId: A, ephemeral: false }) }
    act(() => stub.push({ kind: 'snapshot', rev: 9, state: { ...base, rev: 9, profiles, spaces, containers: { [A]: [{ id: C, name: 'Work', color: 'orange' }] }, containerSites: { [A]: [{ host: 'bank.example', containerId: C }] } } }))
    const calls: { name: string; payload: unknown }[] = []
    ;(stub.clu as unknown as { containers: unknown }).containers = Object.fromEntries(
      ['create', 'update', 'remove', 'clearData', 'setSite', 'setSpaceDefault'].map((name) => [name, (payload: unknown) => (calls.push({ name, payload }), Promise.resolve({ ok: true, value: null }))])
    )
    await flush()
    return { calls, card: within(screen.getByRole('region', { name: 'Containers' })) }
  }

  it('asks before it removes a container or its data', async () => {
    const { calls, card } = await setupContainers()
    fireEvent.click(card.getByRole('button', { name: 'Remove Work' }))
    expect(calls).toEqual([])
    fireEvent.click(within(card.getByRole('alertdialog')).getByRole('button', { name: 'Cancel' }))
    fireEvent.click(card.getByRole('button', { name: 'Clear data of Work' }))
    fireEvent.click(within(card.getByRole('alertdialog')).getByRole('button', { name: 'Clear' }))
    await flush()
    expect(calls).toEqual([{ name: 'clearData', payload: { profileId: A, containerId: C } }])
  })

  it('renames, sets a space default and a site, and refuses junk as a site', async () => {
    const { calls, card } = await setupContainers()
    const name = card.getByRole('textbox', { name: 'Name of Work' })
    fireEvent.change(name, { target: { value: 'Client' } })
    fireEvent.keyDown(name, { key: 'Enter' })
    fireEvent.blur(name)
    fireEvent.change(card.getByLabelText('Home'), { target: { value: C } })
    fireEvent.change(card.getByRole('textbox', { name: 'Site' }), { target: { value: 'not a site' } })
    fireEvent.click(card.getByRole('button', { name: 'Add' }))
    await flush()
    expect(card.getByRole('alert')).toHaveTextContent('Type a site’s address')
    fireEvent.change(card.getByRole('textbox', { name: 'Site' }), { target: { value: 'shop.example' } })
    fireEvent.click(card.getByRole('button', { name: 'Add' }))
    fireEvent.click(card.getByRole('button', { name: 'Remove bank.example' }))
    await flush()
    expect(calls).toEqual([
      { name: 'update', payload: { profileId: A, containerId: C, name: 'Client' } },
      { name: 'setSpaceDefault', payload: { spaceId: S1, containerId: C } },
      { name: 'setSite', payload: { profileId: A, site: 'shop.example', containerId: C } },
      { name: 'setSite', payload: { profileId: A, site: 'bank.example', containerId: null } }
    ])
  })
})

describe('Reader and translation in Advanced', () => {
  it('saves Reader’s look and the language to translate into, app-wide', async () => {
    const { calls } = setup({ hash: '#advanced' })
    await flush()
    fireEvent.change(screen.getByRole('combobox', { name: 'Text size' }), { target: { value: '22' } })
    fireEvent.change(screen.getByRole('combobox', { name: 'Colors' }), { target: { value: 'sepia' } })
    fireEvent.change(screen.getByRole('combobox', { name: 'Translate into' }), { target: { value: 'de' } })
    await flush()
    expect(calls).toEqual([
      { key: 'reader.size', scope: 'global', value: 22 },
      { key: 'reader.theme', scope: 'global', value: 'sepia' },
      { key: 'translate.target', scope: 'global', value: 'de' }
    ])
  })
  it('lists the profile’s translation rules and removes one', async () => {
    const { stub } = setup({ hash: '#advanced' })
    await flush()
    const list = screen.getByRole('group', { name: 'Translation rules' })
    for (const text of ['Always translate Spanish', 'Never translate German', 'Never translate news.example.com']) expect(within(list).getByText(text)).toBeInTheDocument()
    fireEvent.click(within(list).getByRole('button', { name: 'Remove: Never translate German' }))
    expect(stub.calls).toContainEqual({ name: 'translate.removeRule', payload: { profileId: A, rule: 'never-language', value: 'de' } })
  })
  it('says plainly when this Mac’s macOS can’t translate, with no switch that does nothing', async () => {
    setup({ hash: '#advanced', languages: [] })
    await flush()
    expect(screen.getByText(/needs macOS 26 or later/)).toBeInTheDocument()
    expect(screen.queryByRole('switch', { name: /Offer to translate/ })).toBeNull()
  })
})
