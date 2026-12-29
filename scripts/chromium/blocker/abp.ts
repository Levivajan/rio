// The build's side of the filter compiler (src/shared/filters.ts): the version the browser compares, and the two
// resources it reads.
import { createHash } from 'node:crypto'
import { compileFilters, type CompiledFilters } from '../../../src/shared/filters'

export * from '../../../src/shared/filters'

export interface Compiled extends CompiledFilters {
  /** sha256 of the rules and the cosmetic data, 16 hex digits: the browser reinstalls the rules when it changes. */
  version: string
}

/** compileFilters() with its version. */
export function compile(...args: Parameters<typeof compileFilters>): Compiled {
  const c = compileFilters(...args)
  const version = createHash('sha256').update(JSON.stringify({ rules: c.rules, lists: c.lists, cosmetic: c.cosmetic })).digest('hex').slice(0, 16)
  return { version, ...c }
}

/** The two resources the browser reads (IDR_CLU_OVERLAY_PAGE_BLOCKER_RULES_JSON and ..._COSMETIC_JSON). */
export function resources(c: Compiled): { rules: string; cosmetic: string } {
  return { rules: `${JSON.stringify({ version: c.version, lists: c.lists, rules: c.rules })}\n`, cosmetic: `${JSON.stringify({ version: c.version, ...c.cosmetic })}\n` }
}
