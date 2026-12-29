// The panel both reading popovers use: Site controls' look and motion under its button, closed by Escape or a click
// outside.
import { useCallback, useEffect, useRef, useState, type ReactNode } from 'react'
import type { OverlaySurfaceState } from '../../../shared/state'
import { useCluState } from '../../common/useCluState'
import { useCommandBarOpened } from '../../common/useCommandBarOpened'
import { useReducedMotion } from '../../common/useReducedMotion'
import { closeInstance } from '../core/types'
import { popoverPosition, SITE_CONTROLS_CLOSE_MS } from '../extensions/SiteControlsPopover'
import '../extensions/siteControls.css'
import './reading.css'

const NO_SURFACES: OverlaySurfaceState[] = []

export function ReadingPanel({ instance, windowId, label, width, children }: { instance: OverlaySurfaceState; windowId: string; label: string; width: number; children: ReactNode }) {
  const ref = useRef<HTMLDivElement>(null)
  const [closing, setClosing] = useState(false)
  const reduced = useReducedMotion()
  const id = instance.instanceId
  // Only the top light-dismiss surface takes the outside click.
  const top = useCluState((s) => (s.windows[windowId]?.overlay.surfaces ?? NO_SURFACES).filter((i) => i.layer === instance.layer && i.modality === 'light-dismiss').at(-1)?.instanceId === id)
  const dismiss = useCallback(() => setClosing(true), [])
  useCommandBarOpened(windowId, dismiss)
  useEffect(() => {
    if (!closing) return
    const timer = setTimeout(() => closeInstance(id), reduced ? 0 : SITE_CONTROLS_CLOSE_MS)
    return () => clearTimeout(timer)
  }, [closing, reduced, id])
  useEffect(() => {
    ref.current?.focus()
    const onKey = (e: KeyboardEvent) => {
      if (e.key !== 'Escape') return
      e.preventDefault()
      dismiss()
    }
    window.addEventListener('keydown', onKey)
    return () => window.removeEventListener('keydown', onKey)
  }, [dismiss])
  useEffect(() => {
    if (!top) return
    const onDown = (e: PointerEvent) => {
      if (e.target instanceof Node && ref.current?.contains(e.target)) return
      e.stopPropagation()
      dismiss()
    }
    window.addEventListener('pointerdown', onDown, true)
    return () => window.removeEventListener('pointerdown', onDown, true)
  }, [top, dismiss])
  const { arrow, ...pos } = popoverPosition(instance.rect ?? { x: 0, y: 0, width: 0, height: 0 }, { width: window.innerWidth, height: window.innerHeight }, width)
  return (
    <div ref={ref} role="dialog" aria-label={label} tabIndex={-1} className="clu-site-controls clu-reading-panel" data-closing={closing || undefined} style={{ ...pos, width, ['--arrow-x' as string]: `${arrow}px` }} onPointerDown={(e) => e.stopPropagation()}>
      {children}
    </div>
  )
}
