// Which profile the app settings show and save: the one of the
// window they were opened from first, and any other with its own real values, a custom search engine included. The stub
// publishes only the window's profile in state, as the browser does.
import { act, fireEvent, render, screen, waitFor, within } from '@testing-library/react'
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest'
import { defaultProfileState, defaultSpaceState, defaultState, defaultWindowState, type CluState } from '../../../shared/state'
import type { ProfileSettings } from '../../../shared/ipc/data'
import type { Json } from '../../../shared/types'
import { resetProfileChoice } from '../../settings-sections/data/parts/profile'
import { resetProfileSettings } from '../../settings-sections/data/parts/profileSettings'
import { SETTLE_MS } from '../../settings-sections/data/parts/useSetting'
import { stubClu } from '../../../test-utils/stubClu'
import { engineChoices } from './panes/ProfilesPane'
import { SettingsWindow } from './SettingsWindow'

const WIN = '00000000-0000-4000-8000-000000000001'
const A = 'aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaaa'
const B = 'bbbbbbbb-bbbb-4bbb-8bbb-bbbbbbbbbbbb'
const SPACE = 'dddddddd-dddd-4ddd-8ddd-dddddddddddd'
const HARBOR = '00000000-0000-4000-8000-0000000000e1'
const ENGINES = [{ id: 'google', name: 'Google' }, { id: 'duckduckgo', name: 'DuckDuckGo' }, { id: HARBOR, name: 'Harbor Search' }]

/** Settings opened from a window of profile `own`; the browser holds `stored` for each profile. */
function setup(own: string, stored: Record<string, ProfileSettings>, hash = '#profiles', more: Record<string, (p: unknown) => unknown> = {}) {
  history.replaceState(null, '', hash)
  let state: CluState = { ...defaultState(), rev: 1 }
  const publish = () => {
    const values = stored[own]
    state = {
      ...state,
      rev: state.rev + 1,
      profiles: {
        [A]: defaultProfileState({ id: A, name: 'Personal', isDefault: true, ephemeral: false }),
        [B]: defaultProfileState({ id: B, name: 'Work', isDefault: false, ephemeral: false })
      },
      spaces: { [SPACE]: defaultSpaceState({ id: SPACE, name: 'Home', icon: { kind: 'letter' }, color: 'blue', profileId: own, ephemeral: false }) },
      windows: { [WIN]: defaultWindowState({ id: WIN, activeSpaceId: SPACE, kind: 'main', private: false }) },
      settings: { global: {}, byProfile: values ? { [own]: { 'tabs.archiveAfterHours': values.archiveAfterHours, 'search.engineId': values.engineId } } : {} }
    }
    act(() => stub.push({ kind: 'snapshot', rev: state.rev, state }))
  }
  const stub = stubClu({
    'tweaks.list': () => [], 'watches.list': () => [],
    ...more,
    'settings.readProfile': (p) => stored[(p as { profileId: string }).profileId],
    'settings.set': (p) => {
      const { key, scope, value } = p as { key: string; scope: string; value: Json }
      const values = stored[scope] as ProfileSettings
      if (key === 'search.engineId') values.engineId = value as string
      else values.archiveAfterHours = value as number
      if (scope === own) queueMicrotask(publish)
      return null
    }
  })
  window.clu = stub.clu
  render(<SettingsWindow />)
  publish()
  return stub
}
const values = (engineId: string, archiveAfterHours: number): ProfileSettings => ({ engineId, archiveAfterHours, engines: ENGINES })
const engine = () => screen.getByRole<HTMLSelectElement>('combobox', { name: 'Search engine' })
const archive = () => screen.getByRole<HTMLSelectElement>('combobox', { name: 'Archive tabs after' })
const pick = (name: string) => fireEvent.click(within(screen.getByRole('listbox', { name: 'Your Profiles' })).getByText(name))

beforeEach(() => {
  resetProfileChoice()
  resetProfileSettings()
})
afterEach(() => vi.useRealTimers())

describe('the profile the settings show', () => {
  it('starts on the profile of the window they were opened from', () => {
    setup(B, { [A]: values('google', 12), [B]: values('duckduckgo', 168) })
    expect(screen.getByRole('option', { name: /Work/, selected: true })).toBeInTheDocument()
    expect(engine().value).toBe('duckduckgo')
    expect(archive().value).toBe('168')
  })

  it('shows another profile’s own values, and keeps a change there after switching away and back', async () => {
    setup(A, { [A]: values('google', 12), [B]: values('duckduckgo', 168) })
    pick('Work')
    await waitFor(() => expect(engine().value).toBe('duckduckgo'))
    expect(archive().value).toBe('168')
    fireEvent.change(archive(), { target: { value: '720' } })
    pick('Personal')
    expect(archive().value).toBe('12')
    pick('Work')
    await waitFor(() => expect(archive().value).toBe('720'))
  })

  it('lists that profile’s Site tweaks, not the default one’s', async () => {
    const stub = setup(B, { [A]: values('google', 12), [B]: values('google', 12) }, '#advanced')
    await waitFor(() => expect(stub.calls.filter((c) => c.name === 'tweaks.list').at(-1)?.payload).toEqual({ profileId: B }))
  })
})

describe('the search engine', () => {
  it('names a custom engine instead of showing Google, and sets it by its id', async () => {
    const stub = setup(A, { [A]: values(HARBOR, 12), [B]: values('google', 12) })
    await waitFor(() => expect(engine().selectedOptions[0]?.textContent).toBe('Harbor Search'))
    fireEvent.change(engine(), { target: { value: 'google' } })
    fireEvent.change(engine(), { target: { value: HARBOR } })
    expect(stub.calls.filter((c) => c.name === 'settings.set').at(-1)?.payload).toEqual({ key: 'search.engineId', scope: A, value: HARBOR })
  })

  it('offers Rio’s five in their order, then the profile’s own, and always the one in use', () => {
    expect(engineChoices(undefined, 'google').map((c) => c.label)).toEqual(['Google', 'DuckDuckGo', 'Bing', 'Brave Search', 'Ecosia'])
    expect(engineChoices(undefined, HARBOR).at(-1)).toEqual({ value: HARBOR, label: 'Another engine' })
    expect(engineChoices([{ id: HARBOR, name: '' }, { id: 'bing', name: 'Bing' }, { id: 'google', name: 'Google' }], 'ecosia').map((c) => c.label)).toEqual(['Google', 'Bing', 'Unnamed engine', 'Ecosia'])
  })
})

it('an accepted write the browser never publishes shows the stored value again', async () => {
  vi.useFakeTimers()
  const stub = setup(A, { [A]: values('google', 12), [B]: values('google', 12) })
  ;(stub.clu.settings as unknown as { set: () => Promise<unknown> }).set = async () => ({ ok: true, value: null })
  fireEvent.change(archive(), { target: { value: '720' } })
  await act(async () => void (await vi.advanceTimersByTimeAsync(0)))
  expect(archive().value).toBe('720')
  await act(async () => void (await vi.advanceTimersByTimeAsync(SETTLE_MS)))
  expect(archive().value).toBe('12')
})

describe('the profile’s own search engines', () => {
  const field = (name: string) => screen.getByRole('textbox', { name })
  const typed = (name: string, url: string) => {
    fireEvent.change(field('Name of the search engine'), { target: { value: name } })
    fireEvent.change(field('Address of the search engine'), { target: { value: url } })
    fireEvent.click(within(screen.getByRole('form', { name: 'Add a search engine' })).getByRole('button', { name: 'Add search engine' }))
  }

  it('says what is wrong before asking, then adds one and reads the list again', async () => {
    const stored = { [A]: { ...values('google', 12), engines: [...ENGINES] as ProfileSettings['engines'] }, [B]: values('google', 12) }
    const stub = setup(A, stored, '#profiles', {
      'settings.addEngine': (p) => {
        const { name } = p as { name: string }
        stored[A].engines.push({ id: 'new', name, site: 'docs.test', own: true })
        return { id: 'new' }
      }
    })
    await screen.findByRole('form', { name: 'Add a search engine' })
    typed('Docs', 'https://docs.test/')
    expect(screen.getByRole('alert')).toHaveTextContent('%s')
    expect(stub.calls.some((c) => c.name === 'settings.addEngine')).toBe(false)
    typed('Docs', 'https://docs.test/?q=%s')
    expect(await screen.findByRole('button', { name: 'Remove Docs' })).toBeEnabled()
    expect(stub.calls.find((c) => c.name === 'settings.addEngine')?.payload).toEqual({ profileId: A, name: 'Docs', url: 'https://docs.test/?q=%s' })
    expect(screen.queryByRole('alert')).toBeNull()
    expect(screen.queryByRole('button', { name: 'Remove Google' })).toBeNull()
  })

  it('keeps the one in use, and removes another by its id', async () => {
    const own = (id: string, name: string) => ({ id, name, site: `${name}.test`, own: true })
    const stub = setup(A, { [A]: { ...values(HARBOR, 12), engines: [own(HARBOR, 'Harbor'), own('docs', 'Docs')] }, [B]: values('google', 12) }, '#profiles', { 'settings.removeEngine': () => null })
    expect(await screen.findByRole('button', { name: 'Remove Harbor' })).toBeDisabled()
    fireEvent.click(screen.getByRole('button', { name: 'Remove Docs' }))
    await waitFor(() => expect(stub.calls.find((c) => c.name === 'settings.removeEngine')?.payload).toEqual({ profileId: A, engineId: 'docs' }))
  })
})
