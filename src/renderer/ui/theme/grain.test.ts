import { describe, expect, it } from 'vitest'
import { dialValue } from '../../../shared/theme/picker'
import { GRAIN_SD, GRAIN_TILE, TILE_SD, grainAlpha, grainPixels, grainSeed } from './grain'

describe('grainAlpha', () => {
  it('never draws zero grain: the least is the untouched sd 0.6, the most about 4.76 on a mid sidebar', () => {
    expect(grainAlpha(0) * TILE_SD).toBeCloseTo(0.6, 2)
    expect(grainAlpha(0.98) * TILE_SD).toBeCloseTo(4.76, 1)
    expect(grainAlpha(1) * TILE_SD).toBeCloseTo(GRAIN_SD.min + GRAIN_SD.span, 2)
  })

  it('tracks the measured dial between the ends within 0.05 levels', () => {
    // The measured sd per dial angle, read as values on the 0 to 345 degree scale (12 o'clock is the least).
    for (const [deg, sd] of [[51, 1.04], [90, 1.54], [147, 2.16], [184, 2.64], [237, 3.35], [270, 3.8], [321, 4.53], [338, 4.76]] as const) {
      expect(Math.abs(grainAlpha(dialValue(Math.sin((deg * Math.PI) / 180), -Math.cos((deg * Math.PI) / 180))) * TILE_SD - sd)).toBeLessThan(0.05)
    }
  })

  it('grows with grain and reads junk as the least', () => {
    expect(grainAlpha(0.5)).toBeGreaterThan(grainAlpha(0.4))
    expect(grainAlpha(Number.NaN)).toBe(grainAlpha(0))
    expect(grainAlpha(7)).toBe(grainAlpha(1))
  })
})

describe('noise textures', () => {
  it('texture 0 is the original tile; each of the four has its own seed and its own pixels, junk reads as 0', () => {
    expect(grainSeed()).toBe(0xc10)
    expect(grainSeed(0)).toBe(0xc10)
    const seeds = [0, 1, 2, 3].map(grainSeed)
    expect(new Set(seeds).size).toBe(4)
    expect([4, -1, 1.5, Number.NaN].map(grainSeed)).toEqual([0xc10, 0xc10, 0xc10, 0xc10])
    const tiles = seeds.map((s) => grainPixels(GRAIN_TILE, s).join(','))
    expect(new Set(tiles).size).toBe(4)
    expect(grainPixels(GRAIN_TILE, grainSeed(2))).toEqual(grainPixels(GRAIN_TILE, grainSeed(2)))
  })
})
