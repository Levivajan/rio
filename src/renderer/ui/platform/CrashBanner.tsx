// The crash card (clu_crash_notice.h): after Rio quits unexpectedly, the next run shows a card in the update
// card's slot at the bottom of the sidebar. Report opens the bug form with Rio's and macOS's versions filled in, Show
// crash report (only when a report was written during the run that crashed) reveals it in Finder so it can be
// attached, and Dismiss hides the card in every window until the next unexpected quit. Nothing is sent on its own.
import { useState } from 'react'
import { clu } from '../../common/clu'
import { invoke } from '../../common/invoke'
import { useCluState } from '../../common/useCluState'
import './update.css'

export function CrashBanner() {
  const show = useCluState((s) => s.app.crashNotice?.show === true)
  const hasReport = useCluState((s) => s.app.crashNotice?.report === true)
  // Hidden at once on Dismiss; app.crashNotice.show keeps it hidden after that.
  const [dismissed, setDismissed] = useState(false)
  if (!show || dismissed) return null
  const dismiss = async () => {
    setDismissed(true)
    const r = await invoke(clu().platform.dismissCrashNotice())
    if (!r.ok) setDismissed(false)
  }
  return (
    <section className="clu-update" aria-label="Rio quit unexpectedly" data-crash-report="">
      <div className="clu-update-head">
        <p className="clu-update-title">Rio quit unexpectedly</p>
      </div>
      <p className="clu-update-detail">Report what happened so it can be fixed. Nothing is sent until you submit the form.</p>
      <div className="clu-update-actions">
        <button type="button" className="clu-update-button" data-crash-open-form="" onClick={() => void invoke(clu().platform.reportProblem())}>
          Report
        </button>
        <button type="button" className="clu-update-button clu-update-button-quiet" data-crash-dismiss="" onClick={() => void dismiss()}>
          Dismiss
        </button>
      </div>
      {hasReport && (
        <button type="button" className="clu-update-link" data-crash-show-report="" onClick={() => void invoke(clu().platform.showCrashReport())}>
          Show crash report
        </button>
      )}
    </section>
  )
}
