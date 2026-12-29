// The blocked pop-ups of the shown page, under the sign in the URL field, the Mini window toolbar or a Peek's bar: one row per pop-up that opens it, Open All with
// two or more, and Always Allow for the site (Chromium's own pop-up setting, which Site permissions shows too).
import { useEffect, useRef } from 'react'
import { blockedPopupsOf, siteControlsPage } from '../../../shared/state/extensions'
import { clu } from '../../common/clu'
import { invoke } from '../../common/invoke'
import { useCluState } from '../../common/useCluState'
import { closeInstance, type SurfaceProps } from '../core/types'
import { popoverPosition } from './SiteControlsPopover'
import './extensionsMenu.css'
import './blockedPopups.css'

const WIDTH = 300

/** A pop-up's address as a row shows it: no scheme, no www., no lone trailing slash. */
export function popupLabel(url: string): string {
  const text = url.replace(/^https?:\/\/(?:www\.)?/i, '')
  return (/^[^/]+\/$/.test(text) ? text.slice(0, -1) : text) || url
}

export function BlockedPopups({ instance, windowId }: SurfaceProps) {
  const props = (instance.props ?? {}) as { tabId?: unknown }
  const tabId = typeof props.tabId === 'string' ? props.tabId : ''
  const popups = useCluState((s) => blockedPopupsOf(s, windowId, tabId))
  const site = useCluState((s) => s.windows[windowId]?.peek?.host || (siteControlsPage(s, windowId)?.site ?? null))
  const ref = useRef<HTMLDivElement>(null)
  const close = () => closeInstance(instance.instanceId)
  // Every one is open, or the page went.
  const gone = popups.length === 0

  useEffect(() => {
    if (gone) closeInstance(instance.instanceId)
  }, [gone, instance.instanceId])

  useEffect(() => {
    ref.current?.focus()
    const onKey = (e: KeyboardEvent) => {
      if (e.key !== 'Escape') return
      e.preventDefault()
      closeInstance(instance.instanceId)
    }
    window.addEventListener('keydown', onKey)
    return () => window.removeEventListener('keydown', onKey)
  }, [instance.instanceId])

  if (gone) return null
  const { left, top, maxHeight } = popoverPosition(instance.rect ?? { x: 0, y: 0, width: 0, height: 0 }, { width: window.innerWidth, height: window.innerHeight }, WIDTH)
  return (
    <div ref={ref} role="dialog" aria-label="Blocked pop-ups" tabIndex={-1} className="clu-extensions-menu clu-blocked-popups" style={{ left, top, maxHeight, width: WIDTH }} onPointerDown={(e) => e.stopPropagation()}>
      <h2>{popups.length === 1 ? '1 pop-up blocked on this page' : `${popups.length} pop-ups blocked on this page`}</h2>
      <ul className="clu-extensions-menu-list">
        {popups.map((p) => (
          <li key={p.id} className="clu-extensions-menu-item">
            <button type="button" className="clu-extensions-menu-open" data-popup={p.id} title={p.url} aria-label={`Open ${popupLabel(p.url)}`} onClick={() => void invoke(clu().siteControls.showPopups({ tabId, popupId: p.id }))}>
              <span className="clu-extensions-menu-name">{popupLabel(p.url)}</span>
              <span className="clu-blocked-popups-open" aria-hidden="true">
                Open
              </span>
            </button>
          </li>
        ))}
      </ul>
      <div className="clu-extensions-menu-footer">
        {popups.length > 1 ? (
          <button type="button" className="clu-extensions-menu-link" onClick={() => (close(), void invoke(clu().siteControls.showPopups({ tabId })))}>
            {`Open All ${popups.length} Pop-ups`}
          </button>
        ) : null}
        {site ? (
          <button type="button" className="clu-extensions-menu-link" onClick={() => (close(), void invoke(clu().siteControls.allowPopups({ tabId })))}>
            {`Always Allow Pop-ups from ${site}`}
          </button>
        ) : null}
      </div>
    </div>
  )
}
