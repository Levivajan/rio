// The Library button's ring: it shows only while something downloads.
import { act, render, screen } from '@testing-library/react'
import { describe, expect, it } from 'vitest'
import { defaultSpaceState, defaultState, defaultWindowState, type CluState } from '../../../shared/state'
import type { DownloadState } from '../../../shared/capabilities'
import { stubClu } from '../../../test-utils/stubClu'
import { setStateMirrorForTest } from '../../common/store'
import { ArchiveButton } from './ArchiveButton'

const WIN = '00000000-0000-4000-8000-000000000001'
const SPACE = '00000000-0000-4000-8000-0000000000bb'
const PROFILE = '00000000-0000-4000-8000-0000000000aa'

function mount(downloads: Partial<DownloadState>[]) {
  const stub = stubClu()
  window.clu = { ...stub.clu, windowId: WIN }
  setStateMirrorForTest(null)
  render(<ArchiveButton />)
  const base = defaultState()
  const state: CluState = {
    ...base,
    rev: 1,
    spaces: { [SPACE]: defaultSpaceState({ id: SPACE, name: 'Home', icon: { kind: 'letter' }, color: 'blue', profileId: PROFILE, ephemeral: false }) },
    windows: { [WIN]: defaultWindowState({ id: WIN, kind: 'main', private: false, activeSpaceId: SPACE }) },
    downloads: downloads.map((d, i) => ({ id: `d${i}`, profileId: PROFILE, filename: 'a.zip', url: 'https://a.test/a.zip', state: 'progressing', receivedBytes: 0, totalBytes: 0, bytesPerSecond: 0, etaMs: null, startedAt: 0, endedAt: null, exists: true, ...d }))
  }
  act(() => stub.push({ kind: 'snapshot', rev: 1, state }))
}

describe('ArchiveButton', () => {
  it('shows no ring with nothing downloading', () => {
    mount([{ state: 'completed', receivedBytes: 5, totalBytes: 5 }])
    expect(screen.queryByRole('img')).toBeNull()
  })

  it('names how far the downloads are', () => {
    mount([{ receivedBytes: 30, totalBytes: 100 }, { receivedBytes: 10, totalBytes: 100 }])
    expect(screen.getByRole('img', { name: 'Downloading 2, 20%' })).toHaveAttribute('data-state', 'known')
  })

  it('turns when the server sent no size', () => {
    mount([{ receivedBytes: 30, totalBytes: 0 }])
    expect(screen.getByRole('img', { name: 'Downloading 1' })).toHaveAttribute('data-state', 'unknown')
  })
})
