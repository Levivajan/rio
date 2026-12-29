// Ask this page (beta.askOnPage): the one row under the find bar (Cmd+F) while it holds a question
// the page does not contain. It sits in a passive slot sized to the row and never takes focus, so typing stays in the
// find bar. A click, or Return in the find bar (the browser bumps `go`), asks Apple's on-device model about the page
// (command.askPage); the answer shows in the row with "Show on page", which finds the sentence it came from
// (command.showOnPage). A failed question says so in the row; without a model the row closes and is not offered again.
import { useEffect, useRef, useState } from 'react'
import { MAX_SKILL_PROMPT } from '../../../shared/command/skills'
import { clu } from '../../common/clu'
import { invoke } from '../../common/invoke'
import { closeInstance, type SurfaceProps } from '../core/types'
import './askpage.css'

type Phase = { kind: 'offer' } | { kind: 'asking' } | { kind: 'answer'; text: string; quote: string } | { kind: 'failed' }

/** The row's width: the find bar's. */
export const ASK_ROW_WIDTH = 330

export function AskPage({ instance }: SurfaceProps) {
  const props = (instance.props ?? {}) as { question?: unknown; go?: unknown }
  const question = typeof props.question === 'string' ? props.question.replace(/\s+/g, ' ').trim().slice(0, MAX_SKILL_PROMPT) : ''
  const go = typeof props.go === 'number' && Number.isFinite(props.go) ? props.go : 0
  const [phase, setPhase] = useState<Phase>({ kind: 'offer' })
  const live = useRef(true)
  useEffect(() => {
    live.current = true
    return () => {
      live.current = false
    }
  }, [])
  const close = () => closeInstance(instance.instanceId)
  const ask = () => {
    if (phase.kind !== 'offer' || !question) return
    setPhase({ kind: 'asking' })
    void invoke(clu().command.askPage({ question })).then((r) => {
      if (!live.current) return
      if (r.ok && r.value.status === 'answer') setPhase({ kind: 'answer', text: r.value.text, quote: r.value.quote })
      else if (r.ok && r.value.status === 'failed') setPhase({ kind: 'failed' })
      else close()
    })
  }
  // Return in the find bar: the browser bumps `go` while the row shows.
  const lastGo = useRef(go)
  useEffect(() => {
    if (go === lastGo.current) return
    lastGo.current = go
    ask()
  })
  const show = (quote: string) => {
    void clu().command.showOnPage({ quote })
    close()
  }
  if (!question) return null
  // The passive view is the row's own rect: the card fills its width from the view's origin.
  return (
    <div
      className="clu-ask-page"
      role="dialog"
      aria-label="Ask this page"
      data-ask-page={phase.kind}
      style={{ left: 0, top: 0, width: Math.min(ASK_ROW_WIDTH, instance.rect?.width ?? ASK_ROW_WIDTH) }}
      onPointerDown={(e) => e.stopPropagation()}
      onKeyDown={(e) => {
        if (e.key === 'Escape') {
          e.preventDefault()
          close()
        } else if (e.key === 'Enter') {
          e.preventDefault()
          if (phase.kind === 'answer' && phase.quote) show(phase.quote)
          else ask()
        }
      }}
    >
      {phase.kind === 'offer' ? (
        <button type="button" className="clu-ask-page-row" onClick={ask}>
          <span className="clu-ask-page-title">Ask this page</span>
          <span className="clu-ask-page-question">{question}</span>
          <kbd className="clu-ask-page-key">Return</kbd>
        </button>
      ) : (
        <div className="clu-ask-page-answer" role="status" aria-live="polite">
          <span className="clu-ask-page-title">Ask this page</span>
          {phase.kind === 'asking' ? (
            <span className="clu-ask-page-busy">Reading the page…</span>
          ) : phase.kind === 'failed' ? (
            <span className="clu-ask-page-busy">Couldn’t answer this one.</span>
          ) : (
            <span>
              {phase.text}
              {phase.quote ? (
                <>
                  {' '}
                  <button type="button" className="clu-ask-page-show" onClick={() => show(phase.quote)}>
                    Show on page ↓
                  </button>
                </>
              ) : null}
            </span>
          )}
        </div>
      )}
    </div>
  )
}
