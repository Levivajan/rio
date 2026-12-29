// The frame tells the browser its chrome set for the space's tint, so the two-pane split's native pill
// matches the frame's pill between 3 and 4 panes (split.css keys it off data-theme, the same chrome set).
import { act, render } from '@testing-library/react'
import { describe, expect, it } from 'vitest'
import { defaultSpaceState, defaultState, defaultWindowState, type CluState } from '../../../shared/state'
import type { ResolvedMode } from '../../../shared/theme/appearance'
import type { SpaceTheme } from '../../../shared/theme/types'
import { stubClu } from '../../../test-utils/stubClu'
import { usePublishChrome, useTintChrome } from './ThemeBackground'

const WIN = '00000000-0000-4000-8000-000000000001'
const SPACE = '00000000-0000-4000-8000-000000000002'
const PROFILE = '00000000-0000-4000-8000-000000000004'
const pastel: SpaceTheme = { colors: [{ h: 330, s: 0.95 }], intensity: 0.5, grain: 0 }
const deep: SpaceTheme = { colors: [{ h: 240, s: 0 }], intensity: 0.5, grain: 0 }

function state(theme: SpaceTheme | null, resolved: ResolvedMode, rev = 1): CluState {
  const base = defaultState()
  return {
    ...base,
    rev,
    app: { ...base.app, appearance: { ...base.app.appearance, resolved } },
    windows: { [WIN]: defaultWindowState({ id: WIN, kind: 'main', private: false, activeSpaceId: SPACE }) },
    spaces: { [SPACE]: { ...defaultSpaceState({ id: SPACE, name: 'One', icon: { kind: 'letter' }, color: 'pink', profileId: PROFILE, ephemeral: false }), theme } }
  }
}

function Probe({ enabled }: { enabled: boolean }) {
  const chrome = useTintChrome()
  usePublishChrome(chrome, enabled)
  return <div data-chrome={chrome} />
}

const sent = (calls: { name: string; payload: unknown }[]) => calls.filter((c) => c.name === 'shell.setChrome').map((c) => c.payload)

describe('usePublishChrome', () => {
  it('sends the tint chrome, not the mode: light for a pastel in dark mode, dark for a deep color in light mode', () => {
    const stub = stubClu({ 'shell.setChrome': () => null })
    window.clu = { ...stub.clu, windowId: WIN }
    const view = render(<Probe enabled />)
    act(() => stub.push({ kind: 'snapshot', rev: 1, state: state(pastel, 'dark') }))
    expect(view.container.querySelector('[data-chrome]')?.getAttribute('data-chrome')).toBe('light')
    expect(sent(stub.calls).at(-1)).toEqual({ mode: 'light' })

    act(() => stub.push({ kind: 'snapshot', rev: 2, state: state(deep, 'light', 2) }))
    expect(sent(stub.calls).at(-1)).toEqual({ mode: 'dark' })
    view.unmount()
  })

  it('sends once per change, not on every state patch', () => {
    const stub = stubClu({ 'shell.setChrome': () => null })
    window.clu = { ...stub.clu, windowId: WIN }
    const view = render(<Probe enabled />)
    act(() => stub.push({ kind: 'snapshot', rev: 1, state: state(pastel, 'dark') }))
    const before = sent(stub.calls).length
    act(() => stub.push({ kind: 'snapshot', rev: 2, state: state(pastel, 'dark', 2) }))
    expect(sent(stub.calls).length).toBe(before)
    view.unmount()
  })

  it('sends nothing when disabled (the Mini window)', () => {
    const stub = stubClu({ 'shell.setChrome': () => null })
    window.clu = { ...stub.clu, windowId: WIN }
    const view = render(<Probe enabled={false} />)
    act(() => stub.push({ kind: 'snapshot', rev: 1, state: state(pastel, 'dark') }))
    expect(sent(stub.calls)).toEqual([])
    view.unmount()
  })
})
