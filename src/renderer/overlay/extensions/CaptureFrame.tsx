// File ▸ Capture with Background: the captured page as it will be copied, small, with what it sits on (the site's
// color, a color of your own or the desktop picture) and the line under it. The browser holds the capture and draws both
// the preview and the copy (chromium/clu/browser/ui/webui/clu_framed_capture.h); Copy closes the dialog.
import { useEffect, useState } from 'react'
import { CAPTURE_FRAME_KEY, captureLookOf, type CaptureBackground, type CaptureLook, type CapturePreview } from '../../../shared/captureFrame'
import { clu } from '../../common/clu'
import { Button, Toggle } from '../../common/controls'
import { Dialog } from '../../common/Dialog'
import { invoke } from '../../common/invoke'
import { useCluState } from '../../common/useCluState'
import { closeInstance, type SurfaceProps } from '../core/types'
import './captureFrame.css'

const BACKGROUNDS: readonly { value: CaptureBackground; label: string }[] = [
  { value: 'site', label: 'Site color' },
  { value: 'color', label: 'Color' },
  { value: 'wallpaper', label: 'Wallpaper' }
]

export function CaptureFrame({ instance }: SurfaceProps) {
  const saved = useCluState((s) => s.settings.global[CAPTURE_FRAME_KEY])
  const [picked, setPicked] = useState<CaptureLook | null>(null)
  const look = picked ?? captureLookOf(saved)
  const { background, hue, mark } = look
  const [preview, setPreview] = useState<CapturePreview | null>(null)
  const [copying, setCopying] = useState(false)
  const close = () => closeInstance(instance.instanceId)
  const pick = (part: Partial<CaptureLook>) => setPicked({ ...look, ...part })

  useEffect(() => {
    let stale = false
    void clu()
      .capture.preview({ background, hue, mark })
      .then((r) => {
        if (!stale && r.ok) setPreview(r.value)
      })
    return () => {
      stale = true
    }
  }, [background, hue, mark])

  const copy = async () => {
    setCopying(true)
    if (picked) void clu().settings.set({ key: CAPTURE_FRAME_KEY, scope: 'global', value: look })
    const r = await invoke(clu().capture.copy(look))
    if (!r.ok) close()
  }
  return (
    <div className="clu-center clu-capture-frame" data-surface="capture-frame" onPointerDown={(e) => e.stopPropagation()}>
      <Dialog title="Capture with Background" onCancel={close}>
        <form
          onSubmit={(e) => {
            e.preventDefault()
            void copy()
          }}
        >
          <div className="clu-capture-frame-preview">{preview?.image ? <img src={preview.image} alt="The capture as it will be copied" /> : null}</div>
          <div role="radiogroup" aria-label="Background" className="clu-capture-frame-choices">
            {BACKGROUNDS.map((b) => (
              <label key={b.value} data-on={b.value === background || undefined}>
                <input type="radio" name="background" checked={b.value === background} onChange={() => pick({ background: b.value })} />
                {b.label}
              </label>
            ))}
          </div>
          {background === 'color' ? (
            <input type="range" aria-label="Color" className="clu-capture-frame-hue" min={0} max={359} value={hue} onChange={(e) => pick({ hue: Number(e.target.value) })} />
          ) : null}
          {background === 'wallpaper' && preview && !preview.wallpaper ? (
            <p role="status" className="clu-prompt-hint">
              Rio can’t read your wallpaper, so the site’s color stands in.
            </p>
          ) : null}
          <div className="clu-capture-frame-mark">
            <span aria-hidden="true">Add “Captured with Rio”</span>
            <Toggle label="Add “Captured with Rio”" checked={mark} onChange={(on) => pick({ mark: on })} />
          </div>
          <div className="clu-dialog-actions">
            <Button onClick={close}>Cancel</Button>
            <Button type="submit" variant="primary" disabled={copying}>
              Copy
            </Button>
          </div>
        </form>
      </Dialog>
    </div>
  )
}
