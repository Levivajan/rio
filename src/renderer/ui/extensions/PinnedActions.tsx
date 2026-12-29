// The pinned extension actions in the URL pill, before the copy
// button: they show with the pill's own buttons while the pointer is over the sidebar, and always in the toolbar.
// Chromium runs the action: its popup hangs from the clicked button, a side panel opens next to the page card. A
// right-click, or a click where the action does nothing, opens the extension's own menu (Options, Remove, Unpin, …).
// The pins that do not fit stay in Site controls, which lists every extension.
import type { MouseEvent } from 'react'
import type { ActionButton } from '../../../shared/state/extensions'
import { clu } from '../../common/clu'
import { IconButton } from '../../common/IconButton'
import { invoke } from '../../common/invoke'
import { menuLight } from '../../common/menuChrome'
import { useCluState } from '../../common/useCluState'
import './pinnedActions.css'

/** One button's 26 and the 2.25 before it (the pitch of the pill's other two buttons). */
export const PIN_PITCH = 28.25
/** The pill's inset and its copy and Site controls buttons: 14 on the left, --pill-actions on the right. */
const PILL_FIXED = 14 + 58.5
/** The host keeps this much of the pill: some ten characters in the sidebar, a URL in the toolbar. */
const HOST_MIN = { sidebar: 64, toolbar: 220 }

/** How many pins a pill `width` wide shows. */
export function pinsThatFit(width: number, placement: 'sidebar' | 'toolbar'): number {
  return Math.max(0, Math.floor((width - PILL_FIXED - HOST_MIN[placement]) / PIN_PITCH))
}

const rectOf = (e: MouseEvent<HTMLElement>) => {
  const r = e.currentTarget.getBoundingClientRect()
  return { x: r.x, y: r.y, width: r.width, height: r.height }
}

/** The button's name: the action's title (its tooltip), the badge read out after it. */
export function actionLabel(a: ActionButton): string {
  const title = a.title.trim() || a.name
  return a.badge ? `${title}, ${a.badge}` : title
}

/** What an action's button does, in the pill and in Site controls: a click runs the action, or opens its menu where it
 *  does nothing on this page; a right-click opens the menu. */
export function actionHandlers(a: ActionButton) {
  const openMenu = (e: MouseEvent<HTMLElement>) => void invoke(clu().extensions.openActionMenu({ id: a.id, anchor: rectOf(e), light: menuLight() }))
  return {
    onClick: (e: MouseEvent<HTMLElement>) => {
      if (a.enabled) void invoke(clu().extensions.runAction({ id: a.id, anchor: rectOf(e) }))
      else openMenu(e)
    },
    onContextMenu: (e: MouseEvent<HTMLElement>) => {
      e.preventDefault()
      // The pill's own right-click opens the address menu.
      e.stopPropagation()
      openMenu(e)
    }
  }
}

export function PinnedActions({ actions }: { actions: ActionButton[] }) {
  // Extensions ▸ Toolbar Icons ▸ in the menu bar.
  const style = useCluState((s) => s.settings?.global['extensions.iconStyle'])
  if (actions.length === 0) return null
  return (
    <span className="clu-url-pins clu-reveal" data-pinned-actions data-icon-style={style === 'gray' || style === 'letter' ? style : undefined} role="group" aria-label="Pinned extensions">
      {actions.map((a) => (
        <IconButton key={a.id} aria-label={actionLabel(a)} className="clu-url-action clu-pinned-action" data-action={a.id} data-badge={a.badge || undefined} data-idle={!a.enabled || undefined} {...actionHandlers(a)}>
          {/* Chromium draws the badge into the icon; a letter has it as a dot. */}
          {a.icon && style !== 'letter' ? <img src={a.icon} alt="" width={16} height={16} draggable={false} /> : <span className="clu-action-letter">{a.name.slice(0, 1).toUpperCase()}</span>}
        </IconButton>
      ))}
    </span>
  )
}
