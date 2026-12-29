import { act, fireEvent, render, screen } from '@testing-library/react'
import { afterEach, describe, expect, it } from 'vitest'
import { defaultState, defaultTabState, defaultSpaceState, defaultWindowState, type CluState, type OverlaySurfaceState } from '../../../shared/state'
import { stubClu } from '../../../test-utils/stubClu'
import { App } from '../App'
import { barState, installBar, SESSION, WIN as BAR_WIN } from '../command/testing'

const WIN = '00000000-0000-4000-8000-000000000001'
const SPACE = '00000000-0000-4000-8000-0000000000a1'
const P = '00000000-0000-4000-8000-0000000000b1'
const T = '00000000-0000-4000-8000-000000000011'
const SHA = 'a'.repeat(64)

const commandSurface = (props: Record<string, unknown>): OverlaySurfaceState =>
  ({ instanceId: '00000000-0000-4000-8000-0000000000d1', surface: 'command', layer: 'top', modality: 'modal', rect: null, openedFrom: null, focus: true, slot: null, props: { sessionId: SESSION, ...props } }) as unknown as OverlaySurfaceState

function at(search: string) {
  window.history.replaceState(null, '', `/${search}`)
}

function win(s: CluState, id: string) {
  const w = s.windows[id]
  if (!w) throw new Error('missing window')
  return w
}

function setHeight(h: number) {
  Object.defineProperty(window, 'innerHeight', { configurable: true, value: h })
  act(() => void window.dispatchEvent(new Event('resize')))
}

afterEach(() => {
  at('')
  setHeight(768)
})

function playingState(opts: { playing?: boolean; favicon?: string | null } = {}): CluState {
  const s = defaultState()
  s.spaces[SPACE] = defaultSpaceState({ id: SPACE, name: 'Home', icon: { kind: 'letter' }, color: 'blue', profileId: P, ephemeral: false })
  s.tabs[T] = {
    ...defaultTabState({ id: T, profileId: P, spaceId: SPACE, section: 'today', url: 'https://music.youtube.com/watch?v=1', title: 'Midnight City' }),
    mediaPlaying: opts.playing ?? true,
    audible: true,
    mediaActions: ['previous', 'next', 'pip'],
    favicon: opts.favicon === undefined ? `clu://favicon/${SHA}` : opts.favicon
  }
  s.windows[WIN] = { ...defaultWindowState({ id: WIN, kind: 'main', private: false, activeSpaceId: SPACE }), mediaTabId: T }
  return { ...s, rev: 1 }
}

function mountNowPlaying(state: CluState, overrides: Record<string, (p: unknown) => unknown> = {}) {
  at('?layer=top&host=notch&part=now-playing&pw=273&ph=32')
  setHeight(32)
  const stub = stubClu(overrides)
  window.clu = { ...stub.clu, layer: 'top', slot: null }
  render(<App />)
  act(() => stub.push({ kind: 'snapshot', rev: state.rev, state }))
  return stub
}

describe('notch now playing', () => {
  it('shows artwork and a waveform beside the notch while a tab plays', () => {
    mountNowPlaying(playingState())
    const pill = screen.getByRole('button', { name: 'Midnight City' })
    expect(pill.querySelector('img')).toHaveAttribute('src', `clu://favicon/${SHA}`)
    expect(document.querySelector('.clu-notch-wave')).toHaveAttribute('data-playing', 'true')
    expect(document.querySelector('.clu-overlay-root')).toHaveAttribute('data-host', 'notch')
    // Compact: no card until the browser grows the panel.
    expect(screen.queryByRole('region', { name: 'Now playing' })).toBeNull()
  })

  it('opens the card with title, site and space, and drives the tab when the panel grows', () => {
    const stub = mountNowPlaying(playingState(), {
      'media.toggle': () => null,
      'media.previous': () => null,
      'media.next': () => null,
      'media.pictureInPicture': () => null,
      'media.focus': () => null
    })
    setHeight(238)
    const card = screen.getByRole('region', { name: 'Now playing' })
    expect(card).toHaveTextContent('Midnight City')
    expect(card).toHaveTextContent('music.youtube.com · Home')
    fireEvent.click(screen.getByRole('button', { name: 'Pause' }))
    fireEvent.click(screen.getByRole('button', { name: 'Previous track' }))
    fireEvent.click(screen.getByRole('button', { name: 'Next track' }))
    fireEvent.click(screen.getByRole('button', { name: 'Picture in picture' }))
    fireEvent.click(screen.getByRole('button', { name: 'Show Midnight City' }))
    expect(stub.calls.filter((c) => c.name.startsWith('media.')).map((c) => [c.name, c.payload])).toEqual([
      ['media.toggle', { tabId: T }],
      ['media.previous', { tabId: T }],
      ['media.next', { tabId: T }],
      ['media.pictureInPicture', { tabId: T }],
      ['media.focus', { tabId: T }]
    ])
    // Back to the pill when the pointer leaves.
    setHeight(32)
    expect(screen.queryByRole('region', { name: 'Now playing' })).toBeNull()
  })

  it('shows Play and a resting waveform when paused, a letter tile for a junk favicon, nothing without media', () => {
    mountNowPlaying(playingState({ playing: false, favicon: 'javascript:alert(1)' }))
    expect(document.querySelector('.clu-notch-wave')).toHaveAttribute('data-playing', 'false')
    expect(document.querySelector('.clu-notch-pill img')).toBeNull()
    setHeight(238)
    expect(screen.getByRole('button', { name: 'Play' })).toBeInTheDocument()
  })

  it('shows the playback position in the card and seeks where the scrubber is released', () => {
    const s = playingState()
    const t = s.tabs[T]
    if (t) s.tabs[T] = { ...t, mediaPosition: { positionMs: 61_000, durationMs: 180_000, rate: 0, at: Date.now() } }
    const stub = mountNowPlaying(s, { 'media.seek': () => null })
    expect(document.querySelector('.clu-notch-scrub')).toBeNull()
    setHeight(266)
    const scrubber = screen.getByRole('slider', { name: 'Playback position' })
    expect(scrubber).toHaveValue('61000')
    expect(screen.getByText('1:01')).toBeInTheDocument()
    expect(screen.getByText('3:00')).toBeInTheDocument()
    fireEvent.change(scrubber, { target: { value: '120000' } })
    expect(stub.calls.some((c) => c.name === 'media.seek')).toBe(false)
    fireEvent.pointerUp(scrubber)
    expect(stub.calls.filter((c) => c.name === 'media.seek').map((c) => c.payload)).toEqual([{ tabId: T, positionMs: 120_000 }])
  })

  it('shows the tab the browser picked, and no scrubber without a position', () => {
    const OTHER = '00000000-0000-4000-8000-000000000012'
    const s = playingState()
    s.tabs[OTHER] = { ...defaultTabState({ id: OTHER, profileId: P, spaceId: SPACE, section: 'today', url: 'https://video.example.net/', title: 'Talk' }), mediaPlaying: true, audible: true }
    at(`?layer=top&host=notch&part=now-playing&pw=273&ph=32&tab=${OTHER}`)
    setHeight(266)
    const stub = stubClu({})
    window.clu = { ...stub.clu, layer: 'top', slot: null }
    render(<App />)
    act(() => stub.push({ kind: 'snapshot', rev: s.rev, state: s }))
    expect(document.querySelector('.clu-notch-now')).toHaveAttribute('data-media-tab-id', OTHER)
    expect(screen.queryByRole('slider')).toBeNull()
  })

  it('renders nothing when no tab plays', () => {
    const s = playingState()
    s.windows[WIN] = { ...win(s, WIN), mediaTabId: null }
    const t = s.tabs[T]
    if (t) s.tabs[T] = { ...t, mediaPlaying: false, audible: false }
    mountNowPlaying(s)
    expect(document.querySelector('.clu-notch-now')).toBeNull()
  })
})

describe('notch command bar', () => {
  it('shows the notch session inside the black rim, and the window overlay leaves it alone', () => {
    at('?layer=top&host=notch&part=command&notch=1')
    const stub = installBar()
    const s = barState()
    win(s, BAR_WIN).overlay.surfaces = [commandSurface({ host: 'notch' })]
    const view = render(<App />)
    stub.push(s)
    const rim = document.querySelector('.clu-notch-command')
    expect(rim).toHaveAttribute('data-notch', 'true')
    expect(rim?.querySelector('[data-surface="command"] input')).toBeInTheDocument()
    view.unmount()

    // The same state in the window's own top overlay: no bar there.
    at('?layer=top')
    render(<App />)
    stub.push({ ...s, rev: s.rev + 1 })
    expect(document.querySelector('[data-surface="command"]')).toBeNull()
  })

  it('drops the bare bar without a notch, and shows nothing for a window session', () => {
    at('?layer=top&host=notch&part=command&notch=0')
    const stub = installBar()
    const s = barState()
    win(s, BAR_WIN).overlay.surfaces = [commandSurface({ host: 'notch' })]
    const view = render(<App />)
    stub.push(s)
    expect(document.querySelector('.clu-notch-command')).toHaveAttribute('data-notch', 'false')
    view.unmount()

    render(<App />)
    win(s, BAR_WIN).overlay.surfaces = [commandSurface({})]
    stub.push({ ...s, rev: s.rev + 1 })
    expect(document.querySelector('.clu-notch-command')).toBeNull()
  })
})
