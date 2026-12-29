// The magnifier at the right end of the tab row, and the field it opens (also ⌘F, or "/" outside a field): results as
// you type, ↑ ↓ and Return pick one, Esc closes. Picking a result shows its tab, scrolls to its row and lights it up.
import { useCallback, useEffect, useId, useRef, useState } from 'react'
import { IconButton } from '../../common/IconButton'
import { findRow, searchSettings, type SettingsResult } from './search'
import type { SettingsTab } from './tabs'

/** How long the found row stays lit. */
export const FOUND_MS = 1600

const magnifier = (
  <svg width="16" height="16" viewBox="0 0 16 16" fill="none" stroke="currentColor" strokeWidth="1.5" strokeLinecap="round" aria-hidden="true">
    <circle cx="7" cy="7" r="4.6" />
    <path d="m10.4 10.4 3.4 3.4" />
  </svg>
)

const inField = (t: EventTarget | null) => t instanceof HTMLElement && !!t.closest('input, textarea, select, [contenteditable]')

export function SettingsSearch({ tab, go }: { tab: SettingsTab; go: (tab: SettingsTab) => void }) {
  const [open, setOpen] = useState(false)
  const [query, setQuery] = useState('')
  const [at, setAt] = useState(0)
  const [target, setTarget] = useState<SettingsResult | null>(null)
  const input = useRef<HTMLInputElement>(null)
  const box = useRef<HTMLDivElement>(null)
  const id = useId()
  const results = searchSettings(query)
  const selected = Math.min(at, results.length - 1)

  const close = useCallback(() => {
    setOpen(false)
    setQuery('')
    setAt(0)
  }, [])

  useEffect(() => {
    const onKey = (e: KeyboardEvent) => {
      const find = e.metaKey && !e.ctrlKey && !e.altKey && !e.shiftKey && e.key.toLowerCase() === 'f'
      const slash = e.key === '/' && !e.metaKey && !e.ctrlKey && !e.altKey && !inField(e.target)
      // A keycap that is recording took the key first (its listener is on window, capturing).
      if ((!find && !slash) || e.defaultPrevented) return
      e.preventDefault()
      setOpen(true)
      input.current?.select()
    }
    window.addEventListener('keydown', onKey)
    return () => window.removeEventListener('keydown', onKey)
  }, [])
  useEffect(() => {
    if (!open) return
    input.current?.focus()
    const away = (e: PointerEvent) => {
      if (!box.current?.contains(e.target as Node)) close()
    }
    window.addEventListener('pointerdown', away, true)
    return () => window.removeEventListener('pointerdown', away, true)
  }, [open, close])

  // The picked row, once its tab is on screen.
  useEffect(() => {
    if (!target || target.tab !== tab) return
    const pane = document.getElementById('clu-sw-pane')
    const row = pane && findRow(pane, target.label)
    if (!row) return
    row.scrollIntoView({ block: 'center' })
    row.setAttribute('data-found', '')
    // The keyboard goes on from the row: its switch, menu or button.
    row.querySelector<HTMLElement>('button, select, input, a[href]')?.focus({ preventScroll: true })
    const timer = setTimeout(() => {
      row.removeAttribute('data-found')
      setTarget(null)
    }, FOUND_MS)
    return () => {
      clearTimeout(timer)
      row.removeAttribute('data-found')
    }
  }, [target, tab])

  const pick = (r: SettingsResult | undefined) => {
    if (!r) return
    close()
    if (r.tab !== tab) go(r.tab)
    setTarget(r)
  }

  return (
    <div className="clu-sw-find" ref={box}>
      <IconButton aria-label="Search settings" aria-expanded={open} className="clu-sw-find-button" onClick={() => (open ? close() : setOpen(true))}>
        {magnifier}
      </IconButton>
      {open && (
        <div className="clu-sw-find-panel">
          <label className="clu-sw-find-field">
            {magnifier}
            <input
              ref={input}
              type="search"
              role="combobox"
              value={query}
              maxLength={100}
              placeholder="Search settings"
              aria-label="Search settings"
              aria-expanded={results.length > 0}
              aria-controls={`${id}-list`}
              aria-activedescendant={results.length > 0 ? `${id}-${selected}` : undefined}
              onChange={(e) => {
                setQuery(e.currentTarget.value)
                setAt(0)
              }}
              onKeyDown={(e) => {
                if (e.key === 'Escape') close()
                else if (e.key === 'Enter') pick(results[selected])
                else if (e.key === 'ArrowDown' && results.length > 0) setAt((selected + 1) % results.length)
                else if (e.key === 'ArrowUp' && results.length > 0) setAt((selected - 1 + results.length) % results.length)
                else return
                e.preventDefault()
                e.stopPropagation()
              }}
            />
          </label>
          {results.length > 0 && (
            <ul id={`${id}-list`} role="listbox" aria-label="Settings found">
              {results.map((r, i) => (
                <li key={`${r.tab}/${r.title}/${i}`} id={`${id}-${i}`} role="option" aria-selected={i === selected} onPointerMove={() => setAt(i)} onClick={() => pick(r)}>
                  <span>{r.title}</span>
                  <span className="clu-sw-find-where">{r.where}</span>
                </li>
              ))}
            </ul>
          )}
          {query.trim() && results.length === 0 && <p role="status">Nothing matches “{query.trim()}”.</p>}
        </div>
      )}
    </div>
  )
}
