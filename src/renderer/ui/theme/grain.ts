// Grain tile: a 64 px gray noise tile from a seeded PRNG, drawn once into a
// canvas data URL. The window layers it over the theme at grainAlpha (normal blend, so it reads the same on a light
// tint as on a dark one); the empty card takes it as overlay at CARD_GRAIN times that alpha. A space's theme picks one
// of NOISE_TEXTURES tiles with its `noise` index (the editor's "Cycle noise texture" button).
import { NOISE_TEXTURES } from '../../../shared/types'

export const GRAIN_TILE = 64
/** The empty card's overlay grain against the window's alpha: overlay moves a bright card less than the tint. */
export const CARD_GRAIN = 4.5
/** The window noise: never zero. The least grain (the dial at 12 o'clock, where an untouched space sits) is the
 * untouched noise, sd 0.6 levels; the rest follows the measured dial (1.54 at 90 degrees, 2.64 at 184,
 * 3.80 at 270, 4.76 at 338) within 0.04 levels, growing a little faster toward the top of the scale. */
export const GRAIN_SD = { min: 0.6, span: 4.25, curve: 1.15 } as const
/** Standard deviation of the tile's uniform 0 to 255 noise, in levels. */
export const TILE_SD = Math.sqrt((256 * 256 - 1) / 12)

/** The window grain layer's opacity for a grain value: the tile at this alpha moves the tint by GRAIN_SD's sd. */
export function grainAlpha(grain: number): number {
  const g = Number.isFinite(grain) ? Math.min(1, Math.max(0, grain)) : 0
  return Math.round(((GRAIN_SD.min + GRAIN_SD.span * g ** GRAIN_SD.curve) / TILE_SD) * 10000) / 10000
}

/** mulberry32: a small seeded PRNG, so every launch draws the same tile. */
export function seededRandom(seed: number): () => number {
  let a = seed >>> 0
  return () => {
    a = (a + 0x6d2b79f5) >>> 0
    let t = a
    t = Math.imul(t ^ (t >>> 15), t | 1)
    t ^= t + Math.imul(t ^ (t >>> 7), t | 61)
    return ((t ^ (t >>> 14)) >>> 0) / 4294967296
  }
}

/** The seed of noise texture `noise`: texture 0 is the original tile, junk falls back to it. */
export function grainSeed(noise = 0): number {
  const n = Number.isInteger(noise) && noise > 0 && noise < NOISE_TEXTURES ? noise : 0
  return (0xc10 + Math.imul(n, 0x9e3779b9)) >>> 0
}

/** RGBA bytes of the tile: gray noise, opaque. */
export function grainPixels(size = GRAIN_TILE, seed = 0xc10): Uint8ClampedArray<ArrayBuffer> {
  const rand = seededRandom(seed)
  const data = new Uint8ClampedArray(size * size * 4)
  for (let i = 0; i < data.length; i += 4) {
    const v = Math.floor(rand() * 256)
    data[i] = v
    data[i + 1] = v
    data[i + 2] = v
    data[i + 3] = 255
  }
  return data
}

const tiles = new Map<number, string | null>()

/** Texture `noise`'s tile as a data URL, made on first use; null where no 2D canvas exists. */
export function grainTileUrl(noise = 0): string | null {
  const seed = grainSeed(noise)
  const made = tiles.get(seed)
  if (made !== undefined) return made
  const canvas = document.createElement('canvas')
  canvas.width = GRAIN_TILE
  canvas.height = GRAIN_TILE
  let ctx: CanvasRenderingContext2D | null
  try {
    ctx = canvas.getContext('2d')
  } catch {
    ctx = null
  }
  if (!ctx) {
    tiles.set(seed, null)
    return null
  }
  ctx.putImageData(new ImageData(grainPixels(GRAIN_TILE, seed), GRAIN_TILE, GRAIN_TILE), 0, 0)
  const url = canvas.toDataURL('image/png')
  tiles.set(seed, url)
  return url
}
