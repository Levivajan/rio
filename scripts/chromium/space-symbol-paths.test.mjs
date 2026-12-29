import { readFileSync } from 'node:fs'
import { dirname, join } from 'node:path'
import { fileURLToPath } from 'node:url'
import { describe, expect, it } from 'vitest'
import { SPACE_SYMBOL_PATHS } from '../../src/renderer/common/spaceSymbols'
import { SPACE_SYMBOLS } from '../../src/shared/types'

const HEADER = join(dirname(fileURLToPath(import.meta.url)), '../../chromium/clu/browser/ui/webui/clu_space_symbol_paths.h')

describe('native space symbols', () => {
  const header = readFileSync(HEADER, 'utf8')

  it('are the strokes the sidebar draws, in SPACE_SYMBOLS order', () => {
    const rows = [...header.matchAll(/\{"([a-z]+)",\s*\{([^}]*)\}\}/g)].map((m) => [m[1], [...m[2].matchAll(/"([^"]*)"/g)].map((d) => d[1])])
    expect(rows).toEqual(SPACE_SYMBOLS.map((s) => [s, [...SPACE_SYMBOL_PATHS[s]]]))
  })

  it('leave room for the symbol with the most strokes', () => {
    const max = Number(/kMaxSpaceSymbolPaths = (\d+)/.exec(header)?.[1])
    expect(max).toBe(Math.max(...SPACE_SYMBOLS.map((s) => SPACE_SYMBOL_PATHS[s].length)))
  })
})
