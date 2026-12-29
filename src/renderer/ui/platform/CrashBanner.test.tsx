// The crash card against a stub window.clu: shows only after an unexpected quit, Report and Show crash report
// call the browser, and Dismiss hides it at once and stays hidden while the browser says so.
import { act, fireEvent, render, screen, waitFor } from '@testing-library/react'
import { describe, expect, it } from 'vitest'
import { defaultState, type CluState } from '../../../shared/state'
import { stubClu } from '../../../test-utils/stubClu'
import { CrashBanner } from './CrashBanner'

function snapshot(show: boolean, rev = 1, report = true): CluState {
  const base = defaultState()
  return { ...base, rev, app: { ...base.app, crashNotice: { show, report } } }
}

describe('CrashBanner', () => {
  it('stays hidden after a clean exit', () => {
    const stub = stubClu()
    window.clu = stub.clu
    const { container } = render(<CrashBanner />)
    expect(container).toBeEmptyDOMElement()
    act(() => stub.push({ kind: 'snapshot', rev: 1, state: snapshot(false) }))
    expect(container).toBeEmptyDOMElement()
  })

  it('shows after an unexpected quit and reports through the browser', async () => {
    const stub = stubClu({ 'platform.reportProblem': () => ({ status: 'opened' }), 'platform.showCrashReport': () => null })
    window.clu = stub.clu
    render(<CrashBanner />)
    act(() => stub.push({ kind: 'snapshot', rev: 1, state: snapshot(true) }))
    const card = screen.getByRole('region', { name: 'Rio quit unexpectedly' })
    expect(card).toHaveTextContent('Rio quit unexpectedly')
    expect(card).toHaveTextContent('Nothing is sent until you submit the form.')
    fireEvent.click(screen.getByRole('button', { name: 'Report' }))
    fireEvent.click(screen.getByRole('button', { name: 'Show crash report' }))
    await waitFor(() => expect(stub.calls.map((c) => c.name)).toEqual(expect.arrayContaining(['platform.reportProblem', 'platform.showCrashReport'])))
    expect(card).toBeInTheDocument()
  })

  it('offers Report but not Show crash report when the crashed run left no report', () => {
    const stub = stubClu()
    window.clu = stub.clu
    render(<CrashBanner />)
    act(() => stub.push({ kind: 'snapshot', rev: 1, state: snapshot(true, 1, false) }))
    expect(screen.getByRole('button', { name: 'Report' })).toBeInTheDocument()
    expect(screen.queryByRole('button', { name: 'Show crash report' })).toBeNull()
    act(() => stub.push({ kind: 'snapshot', rev: 2, state: snapshot(true, 2, true) }))
    expect(screen.getByRole('button', { name: 'Show crash report' })).toBeInTheDocument()
  })

  it('hides on Dismiss and stays hidden while the browser says so', async () => {
    const stub = stubClu({ 'platform.dismissCrashNotice': () => null })
    window.clu = stub.clu
    const { container } = render(<CrashBanner />)
    act(() => stub.push({ kind: 'snapshot', rev: 1, state: snapshot(true) }))
    fireEvent.click(screen.getByRole('button', { name: 'Dismiss' }))
    expect(container).toBeEmptyDOMElement()
    await waitFor(() => expect(stub.calls.filter((c) => c.name === 'platform.dismissCrashNotice')).toHaveLength(1))
    act(() => stub.push({ kind: 'snapshot', rev: 2, state: snapshot(false, 2) }))
    expect(container).toBeEmptyDOMElement()
  })

  it('comes back when the dismissal fails', async () => {
    // Without an override the stub answers not-implemented, as a call the browser refused.
    const stub = stubClu()
    window.clu = stub.clu
    render(<CrashBanner />)
    act(() => stub.push({ kind: 'snapshot', rev: 1, state: snapshot(true) }))
    fireEvent.click(screen.getByRole('button', { name: 'Dismiss' }))
    await waitFor(() => expect(screen.getByRole('region', { name: 'Rio quit unexpectedly' })).toBeInTheDocument())
  })
})
