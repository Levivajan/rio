// @vitest-environment jsdom
import { act, cleanup, fireEvent, render, screen } from '@testing-library/react'
import { afterEach, describe, expect, it } from 'vitest'
import type { CaptureLook } from '../../../shared/captureFrame'
import { defaultState, type OverlaySurfaceState } from '../../../shared/state'
import { stateMirror } from '../../common/store'
import { stubClu } from '../../../test-utils/stubClu'
import { CaptureFrame } from './CaptureFrame'

const WIN = '00000000-0000-4000-8000-000000000001'
const INST = '77777777-7777-4777-8777-777777777777'
const instance: OverlaySurfaceState = { instanceId: INST, surface: 'capture-frame', layer: 'top', modality: 'modal', rect: null, openedFrom: null, focus: true, slot: null, props: {} }
const flush = () => act(async () => void (await new Promise((r) => setTimeout(r))))

afterEach(cleanup)

async function mount(saved?: CaptureLook, reply: { gone?: boolean; wallpaper?: boolean } = {}) {
  const stub = stubClu({ 'capture.preview': () => ({ image: 'data:image/png;base64,AA==', wallpaper: reply.wallpaper ?? true }), ...(reply.gone ? {} : { 'capture.copy': () => null }), 'settings.set': () => null, 'overlay.close': () => null })
  window.clu = { ...stub.clu, windowId: WIN }
  stateMirror()
  const state = defaultState()
  if (saved) state.settings.global['capture.frame'] = saved
  act(() => stub.push({ kind: 'snapshot', rev: 1, state: { ...state, rev: 1 } }))
  render(<CaptureFrame instance={instance} windowId={WIN} />)
  await flush()
  return stub
}
const named = (stub: Awaited<ReturnType<typeof mount>>, name: string) => stub.calls.filter((c) => c.name === name).map((c) => c.payload)

describe('CaptureFrame', () => {
  it('draws each choice, and Copy copies the last one and keeps it', async () => {
    const stub = await mount()
    expect(screen.getByRole('img')).toHaveAttribute('src', 'data:image/png;base64,AA==')
    expect(screen.queryByRole('slider')).toBeNull()
    fireEvent.click(screen.getByRole('radio', { name: 'Color' }))
    fireEvent.change(screen.getByRole('slider', { name: 'Color' }), { target: { value: '120' } })
    fireEvent.click(screen.getByRole('switch', { name: 'Add “Captured with Rio”' }))
    await flush()
    const look = { background: 'color', hue: 120, mark: true }
    expect(named(stub, 'capture.preview')).toEqual([
      { background: 'site', hue: 225, mark: false },
      { background: 'color', hue: 225, mark: false },
      { background: 'color', hue: 120, mark: false },
      look
    ])
    fireEvent.click(screen.getByRole('button', { name: 'Copy' }))
    await flush()
    expect(named(stub, 'capture.copy')).toEqual([look])
    expect(named(stub, 'settings.set')).toEqual([{ key: 'capture.frame', scope: 'global', value: look }])
    expect(named(stub, 'overlay.close')).toEqual([])
  })

  it('opens on the last choice, and says when the wallpaper cannot be read', async () => {
    const stub = await mount({ background: 'wallpaper', hue: 10, mark: false }, { wallpaper: false })
    expect(screen.getByRole('radio', { name: 'Wallpaper' })).toBeChecked()
    expect(screen.getByRole('status')).toHaveTextContent('can’t read your wallpaper')
    fireEvent.click(screen.getByRole('button', { name: 'Copy' }))
    await flush()
    expect(named(stub, 'settings.set')).toEqual([])
  })

  it('closes on Cancel, and when the capture is gone', async () => {
    const stub = await mount(undefined, { gone: true })
    fireEvent.click(screen.getByRole('button', { name: 'Cancel' }))
    expect(named(stub, 'overlay.close')).toHaveLength(1)
    fireEvent.click(screen.getByRole('button', { name: 'Copy' }))
    await flush()
    expect(named(stub, 'overlay.close')).toEqual([{ instanceId: INST }, { instanceId: INST }])
  })
})
