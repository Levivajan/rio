// What Rio's isolated world of a page offers the browser (CluReadingPage calls it by name). entry.ts installs it once.
import type { ReaderLook } from '../../../shared/reading'
import type { Distilled } from './article'
import { createReader, type ReaderEvent } from './reader'
import { createTranslator, type TextBatch } from './translate'

export interface ReadingApi {
  /** Shows the article Chromium's `distill` finds in the page's own words; false when there is none. */
  show(distill: () => Distilled | null | undefined, look: Partial<ReaderLook> | null): boolean
  look(look: Partial<ReaderLook> | null): void
  hide(): void
  readerEvent(): Promise<ReaderEvent>
  collect(target: string): TextBatch
  collectFrame(target: string): TextBatch
  apply(out: Record<string, unknown>): number
  settle(): void
  more(): Promise<boolean>
  restore(): void
  /** The page as its site made it: no Reader, no translation (a page back from the back/forward cache). */
  reset(): void
}

export function createReading(doc: Document, mode: ShadowRootMode = 'closed'): ReadingApi {
  const reader = createReader(doc, mode)
  const translator = createTranslator(doc, () => reader.root)
  return {
    show: (distill, look) => reader.show(translator.withOriginal(distill), look),
    look: (look) => reader.restyle(look),
    hide: () => reader.hide(),
    readerEvent: () => reader.event(),
    collect: (target) => translator.collect(target),
    collectFrame: (target) => translator.collectFrame(target),
    apply: (out) => translator.apply(out),
    settle: () => translator.settle(),
    more: () => translator.more(),
    restore: () => translator.restore(),
    reset() {
      reader.hide()
      translator.restore()
    }
  }
}

export function installReading(): void {
  const g = globalThis as unknown as { __rioReading?: ReadingApi }
  g.__rioReading ??= createReading(document)
}
