// Tab hover card: a title pill, hung from the pointer. Its passive view is
// the pill's widest size plus a shadow margin (main sized it from the same model); the pill takes its text's width
// and cuts a long title with an ellipsis. Never focused; only Gmail's message list takes pointer input. A Calendar
// row's card is Rio's own 240 x 257 day view, drawn from today's events the browser reads on the
// account's hidden day page; Google's page never shows in it. Until the first read answers the browser sends the plain
// card (the row's icon and title) instead, never a bare frame; the plain card turning into the day view
// (`grown`) changes in place, with no grow. Gmail's card is drawn from the account's
// unread mail: the no-unread card, or the newest unread messages. The
// message list takes the pointer inside its own rect: it holds itself open while the pointer is on it, its rows
// highlight, and a click opens that message in the row's own Gmail tab.
import { useEffect, useState } from 'react'
import { clu } from '../../common/clu'
import { LetterTile } from '../../common/LetterTile'
import { useCluState } from '../../common/useCluState'
import { HOVER_CARD, MAIL_CARD, type HoverCardModel, type MailItem } from '../../../shared/tabs'
import type { SurfaceProps } from '../core/types'
import { cleanDayEvents, cleanNowOffset, dayView, NO_TITLE, NOTHING_LEFT, oneLineChip } from './calendarDay'

export function TabHoverCard({ instance }: SurfaceProps) {
  // `closing`: the browser keeps the title pill for its fade out (LOOK.tooltip.hoverCardOutMs), then removes it.
  const m = (instance.props ?? {}) as Partial<HoverCardModel> & { closing?: unknown; tabId?: unknown }
  if (!m.width || !m.height || typeof m.title !== 'string') return null
  if (m.kind === 'preview') return <DayCard m={m} />
  if (m.kind === 'mail') return <MailCard m={m} tabId={typeof m.tabId === 'string' ? m.tabId : ''} closing={m.closing === true} />
  if (m.icon === true) return <PlainCard title={m.title} tabId={typeof m.tabId === 'string' ? m.tabId : ''} closing={m.closing === true} />
  return (
    <div className="clu-hover-card" role="tooltip" data-closing={m.closing === true || undefined} style={{ margin: HOVER_CARD.margin, maxWidth: HOVER_CARD.maxPill }}>
      {m.title}
    </div>
  )
}

/** A preview site whose live page is not ready to show (getting ready on a first hover, signed out, an
 *  error page, nothing drawn) gets the title pill with the row's icon, never the live card's bare frame. */
function PlainCard({ title, tabId, closing }: { title: string; tabId: string; closing: boolean }) {
  const tab = useCluState((s) => (tabId ? s.tabs[tabId] : undefined))
  const [broken, setBroken] = useState<string | null>(null)
  const favicon = tab && !tab.customIcon && tab.favicon && tab.favicon !== broken ? tab.favicon : null
  return (
    <div className="clu-hover-card clu-hover-card-plain" role="tooltip" data-closing={closing || undefined} style={{ margin: HOVER_CARD.margin, maxWidth: HOVER_CARD.maxPill }}>
      {tab?.customIcon ? <span className="clu-hover-card-emoji" aria-hidden="true">{tab.customIcon}</span>
        : favicon ? <img className="clu-hover-card-icon" src={favicon} alt="" draggable={false} onError={() => setBroken(favicon)} />
        : <LetterTile text={title} size={14} />}
      <span className="clu-hover-card-text">{title}</span>
    </div>
  )
}

/** A Calendar row's card, Rio's own day view of today's events (calendarDay.ts): hour rows
 *  from the current hour, the red now line with its dot, the meetings as chips with their title and time (one line for
 *  a short one), all-day events and "Nothing else today" in the band at the top. The now line moves every 30 s. */
function DayCard({ m }: { m: Partial<HoverCardModel> & { events?: unknown; nowOffset?: unknown } }) {
  const appearance = useCluState((s) => s.app.appearance.resolved) === 'dark' ? 'dark' : 'light'
  const [now, setNow] = useState(() => new Date())
  useEffect(() => {
    const timer = setInterval(() => setNow(new Date()), 30_000)
    return () => clearInterval(timer)
  }, [])
  const site = typeof m.site === 'string' ? m.site.slice(0, 40) : ''
  const view = dayView(cleanDayEvents(m.events), now, cleanNowOffset(m.nowOffset))
  return (
    <div className="clu-live-card clu-day-card" role="tooltip" aria-label={`${site || m.title} preview`} data-site={site} data-appearance={appearance} data-grown={m.grown === true || undefined} style={{ margin: HOVER_CARD.margin }}>
      {view.hours.map((h) => (
        <div key={h.hour} className="clu-day-hour" style={{ top: h.top }}>
          <span>{h.label}</span>
        </div>
      ))}
      {view.chips.map((c, i) => (
        <div key={i} className="clu-day-chip" data-one-line={c.oneLine || undefined} style={{ top: c.top, height: c.height, left: c.left, width: c.width }}>
          {c.oneLine ? <span className="clu-day-chip-title">{oneLineChip(c)}</span> : (
            <>
              <span className="clu-day-chip-title">{c.title || NO_TITLE}</span>
              <span className="clu-day-chip-time">{c.time}</span>
            </>
          )}
        </div>
      ))}
      <div className="clu-day-now" style={{ top: view.now }} />
      {(view.allDay.length > 0 || view.nothingLeft) && (
        <div className="clu-day-band">
          {view.allDay.map((title, i) => <span key={i} className="clu-day-all-day">{title || NO_TITLE}</span>)}
          {view.nothingLeft && <span className="clu-day-nothing" role="status">{NOTHING_LEFT}</span>}
        </div>
      )}
    </div>
  )
}

/** A feed time as the card shows it: the time of day for today, else the month and day; nothing for junk. */
export function mailTime(issued: string, now: Date = new Date()): string {
  const at = new Date(issued.slice(0, 40))
  if (!issued || Number.isNaN(at.getTime())) return ''
  const today = at.toDateString() === now.toDateString()
  return today ? at.toLocaleTimeString('en-US', { hour: 'numeric', minute: '2-digit' }) : at.toLocaleDateString('en-US', { month: 'short', day: 'numeric' })
}

function cleanItems(raw: unknown): MailItem[] {
  if (!Array.isArray(raw)) return []
  const text = (v: unknown, max: number) => (typeof v === 'string' ? v.slice(0, max) : '')
  return raw
    .filter((i): i is Record<string, unknown> => typeof i === 'object' && i !== null)
    .slice(0, MAIL_CARD.maxRows)
    .map((i) => ({ author: text(i.author, 120), title: text(i.title, 300), issued: text(i.issued, 40), url: text(i.url, 2048) }))
}

/** A feed link the card may open: a Gmail page, nothing else. */
export function mailLink(url: string): string | null {
  try {
    const u = new URL(url)
    return u.protocol === 'https:' && u.hostname === 'mail.google.com' ? u.href : null
  } catch {
    return null
  }
}

/** Gmail's card: with no unread mail two centered lines and leaf;
 *  with unread mail and the feed's messages, a header with the count over the newest messages, newest first (sender
 *  and time, the subject under them); with only a count (the feed unavailable), the count alone. Never "No unread
 *  emails" without a source that says so. */
function MailCard({ m, tabId, closing }: { m: Partial<HoverCardModel>; tabId: string; closing: boolean }) {
  // The system appearance (or the user's choice), not the space's tint: light mode shows the light card.
  const appearance = useCluState((s) => s.app.appearance.resolved) === 'dark' ? 'dark' : 'light'
  const n = typeof m.unread === 'number' && Number.isFinite(m.unread) && m.unread > 0 ? Math.floor(m.unread) : 0
  const source = m.mailSource === 'feed' || m.mailSource === 'title' ? m.mailSource : 'unknown'
  const items = n > 0 ? cleanItems(m.mailItems) : []
  const count = `${n.toLocaleString('en-US')} unread email${n === 1 ? '' : 's'}`
  if (items.length > 0) {
    const hold = (held: boolean) => void (tabId && clu().tabs.hover({ tabId, held }))
    return (
      <div
        className="clu-mail-card clu-mail-list"
        role="dialog"
        aria-label={count}
        data-unread={n}
        data-source={source}
        data-appearance={appearance}
        data-closing={closing || undefined}
        style={{ margin: HOVER_CARD.margin }}
        onPointerEnter={() => hold(true)}
        onPointerLeave={() => hold(false)}
      >
        <div className="clu-mail-head">{count}</div>
        <ul className="clu-mail-rows">
          {items.map((item, i) => {
            const link = mailLink(item.url)
            return (
            <li
              key={i}
              className="clu-mail-row"
              data-link={link ? 'true' : undefined}
              onClick={link && tabId ? () => void clu().tabs.openMail({ tabId, url: link }) : undefined}
            >
              <span className="clu-mail-line">
                <span className="clu-mail-from">{item.author || 'Unknown sender'}</span>
                <span className="clu-mail-time">{mailTime(item.issued)}</span>
              </span>
              <span className="clu-mail-subject">{item.title || '(no subject)'}</span>
            </li>
            )
          })}
        </ul>
      </div>
    )
  }
  const text = n > 0 ? count : source === 'unknown' ? 'Open Gmail to check for unread email' : null
  return (
    <div className="clu-mail-card" role="tooltip" data-unread={n} data-source={source} data-appearance={appearance} data-closing={closing || undefined} style={{ margin: HOVER_CARD.margin }}>
      {text ?? (
        <span className="clu-mail-exhale">
          No unread emails, you can exhale!
          <br />
          <span aria-hidden="true">{'\u{1F343}'}</span>
        </span>
      )}
    </div>
  )
}
