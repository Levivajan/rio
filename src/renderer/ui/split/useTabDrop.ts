// Drag a sidebar tab onto a page edge. Tabs owns the row drag and emits it on the dragBus; this hook
// follows that drag (and the window's own pointer events, since the row only sees moves while the pointer is over
// it), hit-tests the pane edge bands and tells main through split.dragState only when the zone changes. Releasing
// over a band sends split.dropTab; the center, the sidebar, Esc or a lost window focus drop nothing.
// The press that began the drag has usually switched to the dragged tab already, so over the page the window shows the
// tab from before the press again and splits with that one; a drag that leaves the page or drops nothing goes back to
// the dragged tab, as the press had it. A favorite takes no split, so none is offered for one.
import { useEffect } from 'react'
import type { CluState } from '../../../shared/state'
import type { Rect } from '../../../shared/types'
import { dragBus, type DragEvent } from '../../common/dragBus'
import { stateMirror } from '../../common/store'
import { dropTargets, hitTabDrop, inside, sameHit, type DropHit, type DropTarget } from './drop'
import { clu } from '../../common/clu'

/** Drop targets of the window now, read at event time so a drag never acts on a stale layout. */
export function windowTargets(s: CluState, windowId: string): { page: Rect | undefined; targets: DropTarget[] } {
  const w = s.windows[windowId]
  const page = w?.shell.layout.pageRect
  return { page, targets: w ? dropTargets(w.splitView, page, w.activeTabId) : [] }
}

/** A tab row of the window's space that a split can hold (CluModelService::CreateSplit). */
export function canSplit(s: CluState, windowId: string, tabId: string | null | undefined): boolean {
  const t = tabId ? s.tabs[tabId] : undefined
  return !!t && t.section !== 'favorite' && t.spaceId === s.windows[windowId]?.activeSpaceId
}

interface Drag {
  tabId: string
  /** The tab on screen before the press, when the press switched to the dragged one. */
  before: string | null
  /** `before` is on screen again in the dragged tab's place. */
  swapped: boolean
  /** Resolves once the browser shows `before`: a hover sent sooner finds no pane to draw over. */
  ready: Promise<unknown> | null
  open: boolean
  hit: DropHit | null
}

export function useTabDrop(windowId: string): void {
  useEffect(() => {
    if (!windowId) return
    let drag: Drag | null = null

    const send = (phase: 'start' | 'hover' | 'end' | 'cancel', tabId: string, hit?: DropHit | null) =>
      void clu().split.dragState({ phase, tabId, ...(hit ? { targetTabId: hit.targetTabId, ...(hit.edge ? { edge: hit.edge } : {}) } : {}) })

    const track = (x: number, y: number) => {
      const d = drag
      if (!d) return
      const s = stateMirror().get()
      if (!canSplit(s, windowId, d.tabId)) return
      const now = windowTargets(s, windowId)
      const page = now.page
      const overPage = !!page && inside(page, x, y)
      if (overPage && !d.swapped && d.before && canSplit(s, windowId, d.before)) {
        d.swapped = true
        d.ready = clu().tabs.activate({ tabId: d.before })
      } else if (!overPage && d.swapped) swapBack(d)
      if (overPage && !d.open) {
        d.open = true
        send('start', d.tabId)
      }
      const targets = d.swapped && d.before && page ? [{ tabId: d.before, rect: page }] : now.targets.filter((t) => canSplit(s, windowId, t.tabId))
      const hit = overPage ? hitTabDrop(targets, x, y, d.tabId) : null
      if (sameHit(hit, d.hit)) return
      d.hit = hit
      if (!d.open) return
      if (!d.ready) return send('hover', d.tabId, hit)
      void d.ready.then(() => {
        d.ready = null
        if (drag === d) send('hover', d.tabId, d.hit)
      })
    }

    /** The dragged tab shows again, as the press left it. */
    const swapBack = (d: Drag) => {
      d.swapped = false
      d.ready = null
      if (stateMirror().get().tabs[d.tabId]) void clu().tabs.activate({ tabId: d.tabId })
    }

    const finish = (drop: boolean) => {
      const d = drag
      drag = null
      window.removeEventListener('pointermove', onMove, true)
      window.removeEventListener('pointerup', onUp, true)
      window.removeEventListener('keydown', onKey, true)
      window.removeEventListener('blur', onBlur)
      if (!d) return
      if (drop && d.hit?.edge) void clu().split.dropTab({ tabId: d.tabId, targetTabId: d.hit.targetTabId, edge: d.hit.edge })
      else if (d.swapped) swapBack(d)
      if (d.open) send(drop && d.hit ? 'end' : 'cancel', d.tabId)
    }

    const onMove = (e: PointerEvent) => track(e.clientX, e.clientY)
    const onUp = (e: PointerEvent) => {
      track(e.clientX, e.clientY)
      finish(true)
    }
    const onKey = (e: KeyboardEvent) => {
      if (e.key !== 'Escape') return
      e.preventDefault()
      finish(false)
    }
    const onBlur = () => finish(false)

    const mine = (e: DragEvent) => drag?.tabId === e.tabId
    const offs = [
      dragBus.on('start', (e) => {
        finish(false)
        // A split on screen keeps its panes through the press (pressSelects), so only a lone page was switched away.
        const split = stateMirror().get().windows[windowId]?.splitView
        const before = e.shownTabId && e.shownTabId !== e.tabId && !split ? e.shownTabId : null
        drag = { tabId: e.tabId, before, swapped: false, ready: null, open: false, hit: null }
        window.addEventListener('pointermove', onMove, true)
        window.addEventListener('pointerup', onUp, true)
        window.addEventListener('keydown', onKey, true)
        window.addEventListener('blur', onBlur)
        track(e.x, e.y)
      }),
      dragBus.on('move', (e) => mine(e) && track(e.x, e.y)),
      dragBus.on('outside', (e) => mine(e) && track(e.x, e.y)),
      dragBus.on('end', (e) => {
        if (!mine(e)) return
        track(e.x, e.y)
        finish(true)
      }),
      dragBus.on('cancel', (e) => mine(e) && finish(false))
    ]
    return () => {
      for (const off of offs) off()
      finish(false)
    }
  }, [windowId])
}
