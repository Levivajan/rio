import { describe, expect, it } from 'vitest'
import { cssTokens } from '../../src/shared/look/tokens'
import { LOOK_HEADER, lookTokenFiles } from './gen-look'

describe('gen-look', () => {
  it('writes the top row center the frame draws from --top-row-y and --top-row-h', () => {
    const header = new Map(lookTokenFiles()).get(LOOK_HEADER) ?? ''
    const css = cssTokens('light')
    const center = parseFloat(css['--top-row-y'] ?? '') + parseFloat(css['--top-row-h'] ?? '') / 2
    expect(center).toBe(23.5)
    expect(header).toContain(`inline constexpr float kTopRowCenterY = ${center}f;`)
  })
})
