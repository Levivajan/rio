import { describe, expect, it } from 'vitest'
import { CAPTURE_FRAME_KEY, captureLookOf, DEFAULT_CAPTURE_LOOK, isCaptureLook } from './captureFrame'
import { readSetting } from './settings'

describe('capture.frame', () => {
  it('reads a choice back, and junk as the default', () => {
    const look = { background: 'wallpaper', hue: 0, mark: true }
    expect(captureLookOf(look)).toEqual(look)
    expect(readSetting(CAPTURE_FRAME_KEY, undefined)).toEqual(DEFAULT_CAPTURE_LOOK)
    // clu_settings_registry_unittest.cc has the same cases.
    for (const junk of [7, {}, { ...look, hue: 360 }, { ...look, hue: 1.5 }, { ...look, background: 'x' }, { ...look, mark: 1 }, { ...look, more: 1 }]) {
      expect(isCaptureLook(junk)).toBe(false)
      expect(captureLookOf(junk)).toEqual(DEFAULT_CAPTURE_LOOK)
    }
  })
})
