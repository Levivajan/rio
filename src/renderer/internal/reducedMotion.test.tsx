// Every internal page puts Reduce Motion on its root (data-reduced-motion), which zeroes the --t-* tokens.
import { act } from '@testing-library/react'
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest'
import { defaultState } from '../../shared/state'
import { stubClu } from '../../test-utils/stubClu'

const PAGES: Record<string, () => Promise<unknown>> = {
  settings: () => import('./settings/main'),
  history: () => import('./history/main'),
  about: () => import('./about/main'),
  extensions: () => import('./extensions/main'),
  template: () => import('./_template/main')
}

beforeEach(() => {
  vi.resetModules()
  delete document.documentElement.dataset.reducedMotion
  document.body.innerHTML = '<div id="root"></div>'
})
afterEach(() => {
  document.body.innerHTML = ''
})

describe('Reduce Motion on the internal pages', () => {
  it.each(Object.keys(PAGES))('%s follows it', async (name) => {
    const stub = stubClu()
    window.clu = stub.clu
    await act(async () => {
      await PAGES[name]?.()
    })
    expect(document.documentElement.dataset.reducedMotion).toBe('false')
    const base = defaultState()
    act(() => stub.push({ kind: 'snapshot', rev: 1, state: { ...base, rev: 1, app: { ...base.app, appearance: { ...base.app.appearance, reduceMotion: true } } } }))
    expect(document.documentElement.dataset.reducedMotion).toBe('true')
  })
})
