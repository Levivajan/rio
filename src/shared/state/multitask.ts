// State fields of the multitask module.
import type { Rect, SpaceId, TabId } from '../types'
import type { BlockedPopup } from './extensions'

/** A Mini window's one page and what its toolbar shows. `tabId` is the page's pageHost id (never a tabs record). */
export interface MiniWindowState {
  tabId: TabId
  targetSpaceId: SpaceId
  targetSpaceName: string
  profileMismatch: boolean
  confirming: boolean
  /** A confirmed move into another profile's space waits for its window: the toolbar's move is off. */
  moving: boolean
  url: string
  title: string
  favicon: string | null
  loading: boolean
  /** 0..1 while loading; the toolbar's 2 px bar. */
  progress: number
  canGoBack: boolean
}

/** One block of a Reader column: a heading, a paragraph, a quote, a list item or preformatted text. */
export interface PeekReaderBlock { kind: 'h' | 'p' | 'quote' | 'li' | 'pre'; text: string }
/** The Peek page's article as Reader shows it (beta.peekReader); `minutes` is the reading time, at least 1. */
export interface PeekReader { title: string; byline: string; minutes: number; blocks: PeekReaderBlock[] }

export interface MultitaskWindowFields {
  /** `favicon` is the peeked page's icon, which the row that opened the Peek shows at its right end. `summary`: a hover
   *  preview's two or three sentences from the on-device model once the page has loaded, else null. `reader`: the
   *  article while Reader shows (the page is hidden then), else null or absent. `blockedPopups`: the pop-ups the page
   *  asked for and did not get. */
  peek: { seq: number; url: string; host: string; title: string; favicon: string | null; canGoBack: boolean; canGoForward: boolean; loading: boolean; originRect: Rect; cardRect: Rect; summary: string | null; reader?: PeekReader | null; blockedPopups?: BlockedPopup[] } | null
  mini: MiniWindowState | null
}
export const defaultMultitaskWindow = (): MultitaskWindowFields => ({ peek: null, mini: null })
