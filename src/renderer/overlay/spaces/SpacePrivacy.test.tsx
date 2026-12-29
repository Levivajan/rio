// Privacy per space: four rows in the space editor that apply at once while beta.spacePrivacy is on, none while off.
import { act, fireEvent, render, screen, waitFor } from '@testing-library/react'
import { describe, expect, it } from 'vitest'
import { SPACE_EDITOR_SURFACE } from '../../../shared/spaces'
import { defaultProfileState, defaultSpaceState, defaultState, defaultWindowState, type CluState } from '../../../shared/state'
import type { OverlaySurfaceState } from '../../../shared/state/core'
import type { SpacePrivacy } from '../../../shared/state/spaces'
import { stubClu } from '../../../test-utils/stubClu'
import { stateMirror } from '../../common/store'
import { SpaceEditorSurface } from './SpaceEditor'
import { readPrivacy } from './SpacePrivacy'

const WIN = '00000000-0000-4000-8000-000000000001'
const SPACE = '00000000-0000-4000-8000-000300000001'
const PROFILE = '00000000-0000-4000-8000-000400000001'

function stateWith(instance: OverlaySurfaceState, on: boolean, privacy: SpacePrivacy | null = null): CluState {
  const base = defaultState()
  const win = defaultWindowState({ id: WIN, kind: 'main', private: false, activeSpaceId: SPACE })
  return {
    ...base,
    rev: 1,
    settings: { ...base.settings, global: { ...base.settings.global, 'beta.spacePrivacy': on } },
    profiles: { [PROFILE]: defaultProfileState({ id: PROFILE, name: 'Work', isDefault: true, ephemeral: false }) },
    spaces: { [SPACE]: { ...defaultSpaceState({ id: SPACE, profileId: PROFILE, name: 'Money', color: 'green', icon: { kind: 'letter' }, ephemeral: false }), privacy } },
    spaceOrder: [SPACE],
    windows: { [WIN]: { ...win, overlay: { surfaces: [instance] } } }
  }
}

function mount(on: boolean, privacy: SpacePrivacy | null = null) {
  const stub = stubClu({ 'spaces.setPrivacy': () => null })
  window.clu = { ...stub.clu, windowId: WIN }
  stateMirror()
  const instance: OverlaySurfaceState = { instanceId: 'i1', surface: SPACE_EDITOR_SURFACE, layer: 'top', modality: 'modal', rect: null, openedFrom: null, focus: true, slot: null, props: { spaceId: SPACE, view: 'space' } }
  act(() => stub.push({ kind: 'snapshot', rev: 1, state: stateWith(instance, on, privacy) }))
  render(<SpaceEditorSurface instance={instance} windowId={WIN} />)
  return { stub, push: (p: SpacePrivacy | null) => act(() => stub.push({ kind: 'snapshot', rev: 2, state: stateWith(instance, on, p) })) }
}

const calls = (stub: ReturnType<typeof stubClu>) => stub.calls.filter((c) => c.name === 'spaces.setPrivacy').map((c) => c.payload)

describe('Privacy per space', () => {
  it('shows no privacy rows with the switch off', () => {
    mount(false, { blockThirdPartyCookies: true, keepNoHistory: true, archiveAfterHours: 24, allowAgents: false })
    expect(screen.getByRole('dialog', { name: 'Edit Space' })).toBeTruthy()
    expect(document.querySelector('[data-space-privacy]')).toBeNull()
  })

  it('shows the enforced rows with the defaults and applies a toggle at once', async () => {
    const { stub, push } = mount(true)
    const group = screen.getByRole('group', { name: 'Privacy' })
    expect(group).toBeTruthy()
    const history = screen.getByRole('switch', { name: 'Keep no history' })
    expect(history.getAttribute('aria-checked')).toBe('false')
    // Stored but not enforced by the browser yet, so not offered.
    expect(screen.queryByRole('switch', { name: 'Block third-party cookies' })).toBeNull()
    expect(screen.queryByRole('switch', { name: 'Allow agents' })).toBeNull()
    expect((screen.getByLabelText('Archive tabs after') as HTMLSelectElement).value).toBe('0')
    fireEvent.click(history)
    expect(calls(stub)).toEqual([{ spaceId: SPACE, keepNoHistory: true }])
    // Shown at once, then kept by the state the browser sends.
    expect(history.getAttribute('aria-checked')).toBe('true')
    push({ blockThirdPartyCookies: false, keepNoHistory: true, archiveAfterHours: 0, allowAgents: true })
    await waitFor(() => expect(screen.getByRole('switch', { name: 'Keep no history' }).getAttribute('aria-checked')).toBe('true'))
  })

  it('sets the space’s archive time from the menu', () => {
    const { stub } = mount(true)
    fireEvent.change(screen.getByLabelText('Archive tabs after'), { target: { value: '168' } })
    expect(calls(stub)).toEqual([{ spaceId: SPACE, archiveAfterHours: 168 }])
    fireEvent.change(screen.getByLabelText('Archive tabs after'), { target: { value: '-1' } })
    expect(calls(stub).at(-1)).toEqual({ spaceId: SPACE, archiveAfterHours: -1 })
  })

  it('reads junk privacy as the defaults', () => {
    expect(readPrivacy(null)).toEqual({ blockThirdPartyCookies: false, keepNoHistory: false, archiveAfterHours: 0, allowAgents: true })
    expect(readPrivacy({ keepNoHistory: 'yes', archiveAfterHours: 5, allowAgents: false })).toEqual({ blockThirdPartyCookies: false, keepNoHistory: false, archiveAfterHours: 0, allowAgents: false })
  })
})
