// Sidebar footer button of the archive module: the Library button ("View Library" with the ⇧⌘L keycaps), pressed
// while the Library is open. Resting on it shows the Library hover peek (LibraryPeek.tsx) and the tooltip.
// While files download a ring around the glyph fills with their progress together (downloadProgress).
import { IconButton } from '../../common/IconButton'
import { useCluState, useWindowId } from '../../common/useCluState'
import { LibraryIcon } from './icons'
import { libraryOpenedFromButton } from './Library'
import { libraryPeekEnter, libraryPeekLeave } from './LibraryPeek'
import { clu } from '../../common/clu'
import { downloadProgress } from '../../../shared/capabilities'
import { useWindowDownloads } from '../capabilities/useWindowDownloads'

const RING = 2 * Math.PI * 13

export function ArchiveButton() {
  const windowId = useWindowId() ?? ''
  const open = useCluState((s) => s.archivePanel[windowId] === true)
  const progress = downloadProgress(useWindowDownloads(windowId))
  return (
    <IconButton
      aria-label="View Library"
      command="archive.open"
      aria-pressed={open}
      className="clu-archive-button"
      onPointerEnter={libraryPeekEnter}
      onPointerLeave={() => libraryPeekLeave()}
      onClick={() => {
        libraryPeekLeave(true)
        if (!open) libraryOpenedFromButton()
        void (open ? clu().archive.close() : clu().archive.open())
      }}
    >
      <LibraryIcon />
      {progress ? (
        <svg className="clu-download-ring" data-state={progress.paused ? 'paused' : progress.fraction === null ? 'unknown' : 'known'} viewBox="0 0 28 28" fill="none" strokeWidth="2" role="img" aria-label={progress.fraction === null ? `Downloading ${progress.count}` : `Downloading ${progress.count}, ${Math.round(progress.fraction * 100)}%`}>
          <circle cx="14" cy="14" r="13" className="clu-download-ring-track" />
          <circle cx="14" cy="14" r="13" className="clu-download-ring-fill" strokeLinecap="round" strokeDasharray={RING} strokeDashoffset={RING * (1 - (progress.fraction ?? 0.25))} transform="rotate(-90 14 14)" />
        </svg>
      ) : null}
    </IconButton>
  )
}
