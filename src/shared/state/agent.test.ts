import { describe, expect, it } from 'vitest'
import { AGENT_ICON_MAX_BYTES, agentIcon } from './agent'

const SIGNATURE = [0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]
const png = (bytes: number[]) => `data:image/png;base64,${btoa(String.fromCharCode(...bytes))}`
const sized = (n: number) => `data:image/png;base64,${btoa(String.fromCharCode(...SIGNATURE) + '\0'.repeat(n - SIGNATURE.length))}`

describe('agentIcon', () => {
  it('keeps a PNG data URL', () => {
    const url = png([...SIGNATURE, 0, 0, 0, 13])
    expect(agentIcon(url)).toBe(url)
  })

  it('drops other types, other encodings and junk', () => {
    expect(agentIcon(undefined)).toBeNull()
    expect(agentIcon(42)).toBeNull()
    expect(agentIcon('')).toBeNull()
    expect(agentIcon('https://example.com/icon.png')).toBeNull()
    expect(agentIcon(png([...SIGNATURE]).replace('image/png', 'image/svg+xml'))).toBeNull()
    expect(agentIcon(`data:image/png,${'%89PNG'}`)).toBeNull()
    expect(agentIcon('data:image/png;base64,iVBORw0KGgo=" onerror="x')).toBeNull()
    expect(agentIcon('data:image/png;base64,iVBORw0KGg')).toBeNull()
  })

  it('needs the PNG signature, not just the label', () => {
    expect(agentIcon(png([0xff, 0xd8, 0xff, 0xe0, 0, 0x10, 0x4a, 0x46, 0x49]))).toBeNull()
    expect(agentIcon(png([0x89, 0x50, 0x4e]))).toBeNull()
  })

  it('takes up to AGENT_ICON_MAX_BYTES and no more', () => {
    expect(agentIcon(sized(AGENT_ICON_MAX_BYTES))).not.toBeNull()
    expect(agentIcon(sized(AGENT_ICON_MAX_BYTES + 1))).toBeNull()
  })
})
