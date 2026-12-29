import { act, fireEvent, render, screen, within } from '@testing-library/react'
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest'
import { defaultProfileState, defaultState } from '../../../shared/state'
import { stubClu } from '../../../test-utils/stubClu'
import { findRow, MAX_RESULTS, searchSettings, SETTINGS_ENTRIES } from './search'
import { FOUND_MS } from './SettingsSearch'
import { SettingsWindow } from './SettingsWindow'
import { SETTINGS_TABS } from './tabs'

const A = '00000000-0000-4000-8000-0000000000a1'
const scrolled: Element[] = []

function setup(hash: string) {
  history.replaceState(null, '', hash)
  const stub = stubClu({ 'import.detect': () => ({ chrome: { installed: [], profiles: [] }, arc: { found: false, previous: 0 }, sources: [], system: 'none', currentSpaceId: null }), 'tweaks.list': () => [], 'watches.list': () => [], 'agent.listSetups': () => ({ agents: [], problem: null }), 'agent.listNotes': () => ({ notes: [] }), 'translate.languages': () => ({ languages: ['en', 'fr'] }) })
  window.clu = stub.clu
  const view = render(<SettingsWindow />)
  act(() => stub.push({ kind: 'snapshot', rev: 1, state: { ...defaultState(), rev: 1, profiles: { [A]: defaultProfileState({ id: A, name: 'Personal', isDefault: true, ephemeral: false }) } } }))
  return view
}
const pane = () => document.getElementById('clu-sw-pane') as HTMLElement
const cmdF = () => fireEvent.keyDown(document.body, { key: 'f', metaKey: true })
const field = () => screen.getByRole('combobox', { name: 'Search settings' })

beforeEach(() => {
  scrolled.length = 0
  Element.prototype.scrollIntoView = function () {
    scrolled.push(this)
  }
})
afterEach(() => vi.useRealTimers())

describe('the index', () => {
  it.each(SETTINGS_TABS)('%s: every row it names is on the tab, and every switch on the tab has a row', async (tab) => {
    setup(`#${tab}`)
    await act(async () => {
      await Promise.resolve()
    })
    const labels = SETTINGS_ENTRIES.filter((e) => e.tab === tab).map((e) => e.label)
    expect(labels.length).toBeGreaterThan(0)
    expect(labels.filter((l) => !findRow(pane(), l))).toEqual([])
    const switches = within(pane()).queryAllByRole('switch').map((s) => s.getAttribute('aria-label'))
    expect(switches.filter((s) => !labels.includes(s ?? ''))).toEqual([])
  })

  it('finds rows by label first, then by other words, and shortcuts by name', () => {
    expect(searchSettings('  ')).toEqual([])
    expect(searchSettings('restore')[0]).toMatchObject({ tab: 'general', title: 'Restore windows from the last session', where: 'General' })
    expect(searchSettings('dark mode')[0]).toMatchObject({ tab: 'advanced', label: 'Appearance' })
    expect(searchSettings('adblock').map((r) => r.title)).toEqual(['Block ads and trackers', 'Block ads', 'Filter lists', 'My filters'])
    expect(searchSettings('close tab').at(-1)).toMatchObject({ tab: 'shortcuts', title: 'Close Tab' })
    expect(searchSettings('e').length).toBe(MAX_RESULTS)
    expect(searchSettings('zzzz')).toEqual([])
  })
})

describe('the field', () => {
  it('⌘F opens it, Return goes to the row on its tab and lights it for a moment, with the keyboard on its control', () => {
    vi.useFakeTimers()
    setup('#general')
    expect(screen.queryByRole('combobox', { name: 'Search settings' })).toBeNull()
    cmdF()
    expect(field()).toHaveFocus()
    fireEvent.change(field(), { target: { value: 'full url' } })
    fireEvent.keyDown(field(), { key: 'Enter' })
    expect(screen.queryByRole('combobox', { name: 'Search settings' })).toBeNull()
    expect(screen.getByRole('tab', { name: 'Advanced' })).toHaveAttribute('aria-selected', 'true')
    const row = findRow(pane(), 'Show full URL when Toolbar is enabled') as HTMLElement
    expect(scrolled).toEqual([row])
    expect(row).toHaveAttribute('data-found')
    expect(screen.getByRole('switch', { name: 'Show full URL when Toolbar is enabled' })).toHaveFocus()
    act(() => vi.advanceTimersByTime(FOUND_MS))
    expect(row).not.toHaveAttribute('data-found')
  })

  it('↓ and ↑ go around the results, a click picks one, and a row on the same tab is found too', () => {
    setup('#general')
    fireEvent.click(screen.getByRole('button', { name: 'Search settings' }))
    fireEvent.change(field(), { target: { value: 'startup' } })
    const options = () => screen.getAllByRole('option')
    expect(options().map((o) => o.firstChild?.textContent)).toEqual(['Open Rio at login', 'Restore windows from the last session', 'Start on a new tab'])
    fireEvent.keyDown(field(), { key: 'ArrowUp' })
    expect(options()[2]).toHaveAttribute('aria-selected', 'true')
    fireEvent.keyDown(field(), { key: 'ArrowDown' })
    expect(options()[0]).toHaveAttribute('aria-selected', 'true')
    fireEvent.click(options()[1] as HTMLElement)
    expect(findRow(pane(), 'Restore windows from the last session')).toHaveAttribute('data-found')
  })

  it('"/" opens it, says when nothing matches, and Esc or a click outside closes it', () => {
    setup('#links')
    fireEvent.keyDown(document.body, { key: '/' })
    fireEvent.change(field(), { target: { value: 'qqq' } })
    expect(screen.getByText('Nothing matches “qqq”.')).toBeInTheDocument()
    fireEvent.keyDown(field(), { key: 'Escape' })
    expect(screen.queryByRole('combobox', { name: 'Search settings' })).toBeNull()
    cmdF()
    expect(field()).toHaveValue('')
    fireEvent.pointerDown(pane())
    expect(screen.queryByRole('combobox', { name: 'Search settings' })).toBeNull()
  })

  it('leaves "/" to the shortcut search and a recording keycap its keys', () => {
    setup('#shortcuts')
    fireEvent.keyDown(screen.getByRole('searchbox', { name: 'Search shortcuts' }), { key: '/' })
    expect(screen.queryByRole('combobox', { name: 'Search settings' })).toBeNull()
    fireEvent.click(screen.getByRole('button', { name: /^Close Tab:/ }))
    fireEvent.keyDown(document.body, { key: 'f', code: 'KeyF', metaKey: true })
    expect(screen.queryByRole('combobox', { name: 'Search settings' })).toBeNull()
  })
})
