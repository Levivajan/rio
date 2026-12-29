import { describe, expect, it } from 'vitest'
import { downloadProgress, type DownloadPhase } from './capabilities'

const row = (state: DownloadPhase, receivedBytes: number, totalBytes: number) => ({ state, receivedBytes, totalBytes })

describe('downloadProgress', () => {
  it('is nothing with no download under way', () => {
    expect(downloadProgress([])).toBeNull()
    expect(downloadProgress([row('completed', 10, 10), row('cancelled', 1, 10), row('interrupted', 1, 10)])).toBeNull()
  })

  it('counts the bytes of every running download together, never past the whole', () => {
    expect(downloadProgress([row('progressing', 50, 100), row('paused', 100, 300), row('completed', 9, 9)])).toEqual({ count: 2, fraction: 0.375, paused: false })
    expect(downloadProgress([row('progressing', 500, 100)])?.fraction).toBe(1)
  })

  it('has no fraction while a size is unknown, and is paused only when all are', () => {
    expect(downloadProgress([row('progressing', 50, 0), row('progressing', 50, 100)])).toEqual({ count: 2, fraction: null, paused: false })
    expect(downloadProgress([row('paused', 1, 2), row('paused', 1, 2)])?.paused).toBe(true)
  })
})
