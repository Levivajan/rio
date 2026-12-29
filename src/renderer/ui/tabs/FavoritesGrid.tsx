// Favorites grid: icon tiles for the profile of the window's space, shared by every space of
// that profile. The width sets the columns (2 below 173, 3 from 173, 4 from 228; tiles 47 tall
// and as wide as the columns make them); tiles stretch to fill the row when there
// are fewer; the 16 pt favicon sits alone in the tile with no loaded state. A hover shows no title
// tooltip and a tile carries no speaker badge (audio shows only on rows and the media bar). The active
// tile takes the selected row's fill (it follows the theme) and a ring in its site icon's own color, such as a
// gold ring on Meet, the space's accent while the browser has no icon color for it, and a page whose title carries an unread count gets a 5 pt red dot on the favicon's
// top right corner. A Gmail tile's dot and its card show one count (gmailUnread): the newer of its account's fresh
// feed count (mailUnread) and its live page's own title count (titleUnread); an asleep tile has no title count.
// Tiles drag and select like rows (multi-select) and select on the press, as rows do;
// with zero favorites a drag gets a zero-height drop marker, so nothing moves. A preview site's favorite
// (Gmail, and Calendar or Meet on an account the browser can read: livePreviewUrl, as TabRow) opens its card on the
// sidebar just under the tile, 230 ms into a hover; other tiles show nothing on hover.
import { memo, type CSSProperties } from 'react'
import type { TabState } from '../../../shared/state'
import { sameItems, useCluState, useWindowId } from '../../common/useCluState'
import { hoverEnter, hoverLeave, hoverPointerLeave } from './hoverCard'
import { ContainerMark } from './ContainerMark'
import { RowIcon } from './RowIcon'
import { openRowMenu } from './renaming'
import { rowView } from './rowModel'
import { actingTabs, contextMenuFor, selectOnClick, useSelected } from './selection'
import { pressRow, useDrag, useDropFlip } from './useSidebarDrag'
import './tabs.css'
import { clu } from '../../common/clu'
import { SIDEBAR_WIDTH } from '../../../shared/shell/layout'
import { favoriteColumns } from '../../../shared/shell/sidebarMetrics'
import { gmailUnread, isMailPreview, livePreviewUrl, mailCardAnchor, MAIL_PREVIEW } from '../../../shared/tabs'

/**
 * The ring color of a selected tile: the browser's #rrggbb for the site icon, anything else ignored. A color
 * Chromium's k-means falls back to for a monochrome icon (white for a transparent or white-on-clear one, black for a
 * GitHub glyph, gray from a two-tone icon's edges) would draw an invisible or faint ring, so it leaves the accent:
 * HSL lightness below 0.15 or above 0.85, or saturation under 0.15, the bounds the k-means itself prefers.
 */
export const ringColor = (tab: TabState): string | null => {
  const hex = tab.iconColor
  if (!hex || !/^#[0-9a-f]{6}$/i.test(hex)) return null
  const rgb = [1, 3, 5].map((i) => parseInt(hex.slice(i, i + 2), 16) / 255)
  const max = Math.max(...rgb)
  const min = Math.min(...rgb)
  const l = (max + min) / 2
  const s = max === min ? 0 : (max - min) / (1 - Math.abs(2 * l - 1))
  return l < 0.15 || l > 0.85 || s < 0.15 ? null : hex
}

// Memoized: a patch to one favorite's tab re-renders that tile only.
const FavoriteTile = memo(function FavoriteTile({ tab, active }: { tab: TabState; active: boolean }) {
  const v = rowView(tab)
  const mail = isMailPreview(tab.url)
  const preview = mail || livePreviewUrl(tab.url) !== null
  const loaded = tab.lifecycle === 'live'
  const unread = tab.unreadBadge && (!mail ? v.unread : (gmailUnread(tab).unread ?? 0) > 0)
  const selected = useSelected(tab.id)
  const ring = ringColor(tab)
  return (
    <div
      role="listitem"
      className="clu-favorite"
      data-tab-id={tab.id}
      data-active={String(active)}
      data-loaded={String(loaded)}
      data-loading={String(tab.loading)}
      data-audible={String(tab.audible)}
      data-muted={String(tab.muted)}
      data-off-pinned={String(v.offPinned)}
      data-selected={String(selected)}
      data-unread={String(unread)}
      style={ring ? ({ '--favorite-ring': ring } as CSSProperties) : undefined}
      onPointerEnter={
        preview
          ? (e) => {
              // Every preview card hangs from the tile's lower right corner, 3.5 over it, on top
              // of the sidebar (the first tile's card at left
              // 65, top 133.5); a tile in a later column hangs it at the first column's place, so it starts inside
              // the sidebar (mailCardAnchor). The browser keeps it inside the window (HoverCardRect).
              const r = e.currentTarget.getBoundingClientRect()
              const grid = e.currentTarget.parentElement ?? e.currentTarget
              const first = grid.querySelector('.clu-favorite') ?? e.currentTarget
              const at = mailCardAnchor(r, first.getBoundingClientRect().right)
              hoverEnter(tab.id, e.currentTarget, at, MAIL_PREVIEW.delayMs, mail)
            }
          : undefined
      }
      onPointerLeave={preview ? hoverPointerLeave : undefined}
      onPointerDown={(e) => {
        if (preview) hoverLeave()
        pressRow(e, tab.id, actingTabs(tab.id))
        if (e.button === 0 && !e.metaKey && !e.shiftKey && !e.ctrlKey && !active) void clu().tabs.activate({ tabId: tab.id })
      }}
    >
      <button
        type="button"
        className="clu-favorite-tile"
        aria-label={v.title}
        aria-current={active ? 'page' : undefined}
        // The press already selected the tile; a click only changes the selection, or activates from the keyboard.
        onClick={(e) => selectOnClick(e, tab.id) || (e.detail === 0 && void clu().tabs.activate({ tabId: tab.id }))}
        onContextMenu={(e) => {
          e.preventDefault()
          void openRowMenu(tab.id, e.clientX, e.clientY, contextMenuFor(tab.id))
        }}
      >
        <span className="clu-favorite-icon">
          <RowIcon tab={tab} title={v.title} />
        </span>
        {unread ? <span className="clu-favorite-unread" aria-hidden="true" /> : null}
        <ContainerMark tab={tab} className="clu-favorite-container" />
      </button>
    </div>
  )
})

export function FavoritesGrid() {
  const windowId = useWindowId() ?? ''
  const ids = useCluState((s) => {
    const spaceId = s.windows[windowId]?.activeSpaceId
    const profileId = spaceId ? s.spaces[spaceId]?.profileId : undefined
    return (profileId ? s.favorites[profileId] : undefined) ?? []
  }, sameItems)
  const shown = useCluState((s) => ids.map((id) => s.tabs[id]).filter((t): t is TabState => !!t), sameItems)
  const activeTabId = useCluState((s) => s.windows[windowId]?.activeTabId ?? null)
  const width = useCluState((s) => s.windows[windowId]?.shell.layout.sidebarRect.width ?? SIDEBAR_WIDTH)
  const columns = Math.max(1, Math.min(favoriteColumns(width), shown.length))
  const dragging = useDrag((v) => v.dragging)
  useDropFlip()
  if (shown.length === 0)
    return dragging ? <div className="clu-drop-marker" data-drop-zone="favorites" aria-hidden="true" /> : null
  return (
    <div className="clu-favorites" role="list" aria-label="Favorites" data-count={shown.length} data-columns={columns} style={{ gridTemplateColumns: `repeat(${columns}, minmax(0, 1fr))` }}>
      {shown.map((t) => (
        <FavoriteTile key={t.id} tab={t} active={t.id === activeTabId} />
      ))}
    </div>
  )
}
