// Watched pages (Notify Me of Changes): what Settings shows and sets for each. The browser owns the list
// (chromium/clu/browser/site/clu_page_watch_rules.h) and checks these values again.

/** How often Rio looks at a watched page, in minutes. */
export const WATCH_EVERY = [15, 60, 360, 1440] as const
export type WatchEvery = (typeof WATCH_EVERY)[number]
export const WATCH_EVERY_LABELS: Record<WatchEvery, string> = { 15: 'Every 15 minutes', 60: 'Every hour', 360: 'Every 6 hours', 1440: 'Every day' }
/** Words to look for, in characters. */
export const MAX_WATCH_LOOK_FOR = 100

export interface WatchedPage {
  url: string
  title: string
  /** The container the page is read in; '' for the profile's own data. */
  container: string
  containerName: string
  /** Only a new line with all of these words is told; '' for any new line. */
  lookFor: string
  every: WatchEvery
  /** When Rio last looked, in ms; null before the first look. */
  checkedAt: number | null
}
