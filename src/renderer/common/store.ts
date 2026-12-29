// Renderer state mirror: applies the snapshot and patches from clu:state; a rev gap refetches.
import { applyPatch, defaultState, type CluState, type StateMessage } from '../../shared/state'
import { clu } from './clu'

type Listener = () => void

export interface StateMirror {
  get(): CluState
  hasSnapshot(): boolean
  subscribe(fn: Listener): () => void
  /** Feeds one message from the channel (exposed for unit tests). */
  receive(msg: StateMessage): void
}

export function createStateMirror(refetch: () => Promise<CluState | null>): StateMirror {
  let state: CluState = defaultState()
  let rev = -1
  let has = false
  let refetching = false
  // Patches that came while a refetch ran. The reply and the patches travel on two pipes with no order between them, so
  // the reply can be older than a patch already here.
  let waiting: Extract<StateMessage, { kind: 'patch' }>[] = []
  const listeners = new Set<Listener>()
  const notify = () => {
    for (const fn of listeners) fn()
  }

  /** Applies the waiting patches that follow the state. True when one is still ahead of it by more than a step. */
  function drain(): boolean {
    for (const next of waiting.sort((a, b) => a.rev - b.rev)) {
      if (next.rev !== rev + 1) continue
      state = { ...applyPatch(state, next.ops), rev: next.rev }
      rev = next.rev
    }
    waiting = waiting.filter((p) => p.rev > rev)
    return waiting.length > 0
  }

  /** One refetch at a time. A failed one, or one the patches have already left behind, is tried once more. */
  function resync(retry = true): void {
    if (refetching) return
    refetching = true
    void refetch()
      .catch(() => null)
      .then((s) => {
        refetching = false
        const before = state
        const ok = !!s && typeof s.rev === 'number' && s.rev >= rev
        if (ok) {
          state = s
          rev = s.rev
          has = true
        }
        const behind = has ? drain() : waiting.length > 0
        if (behind && retry) resync(false)
        // Given up for now: the next patch asks again.
        else waiting = []
        if (state !== before) notify()
      })
  }

  return {
    get: () => state,
    hasSnapshot: () => has,
    subscribe(fn) {
      listeners.add(fn)
      return () => listeners.delete(fn)
    },
    receive(msg) {
      if (msg.kind === 'snapshot') {
        if (msg.rev < rev) return
        state = msg.state
        rev = msg.rev
        has = true
        drain()
        return notify()
      }
      if (has && msg.rev <= rev) return
      if (!has || refetching || msg.rev !== rev + 1) {
        waiting.push(msg)
        return resync()
      }
      state = applyPatch(state, msg.ops)
      state = { ...state, rev: msg.rev }
      rev = msg.rev
      notify()
    }
  }
}

let mirror: StateMirror | null = null

/** The process-wide mirror, subscribed to window.clu on first use. */
export function stateMirror(): StateMirror {
  if (mirror) return mirror
  const m = createStateMirror(async () => {
    const r = await clu().state.get()
    return r.ok ? r.value : null
  })
  mirror = m
  clu().onState((msg) => m.receive(msg))
  return m
}

/** Test seam. */
export function setStateMirrorForTest(m: StateMirror | null): void {
  mirror = m
}
