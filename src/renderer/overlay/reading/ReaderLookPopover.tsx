// Reader's text and colors: font, size, column width and theme. Each choice saves at once as
// an app-wide setting, and the browser restyles every open Reader from it.
import type { ReactNode } from 'react'
import { READER_FONTS, READER_KEYS, READER_TEXT_SIZES, READER_THEMES, READER_WIDTHS, stepReaderSize } from '../../../shared/reading'
import { useSetting } from '../../settings-sections/data/parts/useSetting'
import type { SurfaceProps } from '../core/types'
import { FONT_LABELS, THEME_LABELS, WIDTH_LABELS } from '../../settings-sections/reading/labels'
import { ReadingPanel } from './ReadingPanel'

const WIDTH = 236

function Choices<T extends string>({ settingKey, label, options, labels, face }: { settingKey: string; label: string; options: readonly T[]; labels: Record<T, string>; face?: (v: T) => ReactNode }) {
  const { value, error, set } = useSetting(settingKey, 'global')
  return (
    <div className="clu-reading-field">
      <div role="radiogroup" aria-label={label} className="clu-reading-choices" data-setting={settingKey}>
        {options.map((o) => (
          <button key={o} type="button" role="radio" aria-checked={value === o} aria-label={labels[o]} title={labels[o]} data-value={o} onClick={() => set(o)}>
            {face ? face(o) : labels[o]}
          </button>
        ))}
      </div>
      {error ? (
        <p role="alert" className="clu-reading-note">
          {error}
        </p>
      ) : null}
    </div>
  )
}

function Size() {
  const { value, set } = useSetting(READER_KEYS.size, 'global')
  const size = Number(value)
  return (
    <div className="clu-reading-size" role="group" aria-label="Text size">
      <button type="button" aria-label="Smaller text" disabled={size <= READER_TEXT_SIZES[0]} onClick={() => set(stepReaderSize(size, -1))}>
        <span data-size="small">A</span>
      </button>
      <output aria-live="polite">{size}</output>
      <button type="button" aria-label="Larger text" disabled={size >= (READER_TEXT_SIZES.at(-1) ?? 0)} onClick={() => set(stepReaderSize(size, 1))}>
        <span data-size="large">A</span>
      </button>
    </div>
  )
}

const COLUMN: Record<(typeof READER_WIDTHS)[number], number> = { narrow: 7, medium: 11, wide: 16 }

export function ReaderLookPopover({ instance, windowId }: SurfaceProps) {
  return (
    <ReadingPanel instance={instance} windowId={windowId} label="Reader text and colors" width={WIDTH}>
      <div className="clu-reading-body">
        <Size />
        <Choices settingKey={READER_KEYS.font} label="Font" options={READER_FONTS} labels={FONT_LABELS} />
        <Choices
          settingKey={READER_KEYS.width}
          label="Column width"
          options={READER_WIDTHS}
          labels={WIDTH_LABELS}
          face={(w) => (
            <svg width="20" height="14" viewBox="0 0 20 14" stroke="currentColor" strokeWidth="1.4" strokeLinecap="round" aria-hidden="true">
              {[2.5, 7, 11.5].map((y) => (
                <path key={y} d={`M${10 - COLUMN[w] / 2} ${y}h${COLUMN[w]}`} />
              ))}
            </svg>
          )}
        />
        <Choices settingKey={READER_KEYS.theme} label="Colors" options={READER_THEMES} labels={THEME_LABELS} face={(t) => <span className="clu-reading-swatch" data-swatch={t} />} />
      </div>
    </ReadingPanel>
  )
}
