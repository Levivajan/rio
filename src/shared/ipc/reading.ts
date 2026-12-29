// Contract for Reader and page translation. The page is a row of the calling window; the
// language and site a rule is about come from that page, never from the payload.
import { id, rect, str, z } from '../schema'
import { optionalTab } from './common'
import { defineCommand, out, type Surface } from './define'

const PAGE_SURFACES: readonly Surface[] = ['ui', 'overlay', 'mini-ui']
const SETTINGS: readonly Surface[] = ['internal:settings']
const language = () => z.string().regex(/^[a-z]{2,3}(-[A-Za-z0-9]{2,8}){0,3}$/).max(24)

export const TRANSLATE_RULES = ['always-language', 'never-language', 'never-site'] as const
export type TranslateRule = (typeof TRANSLATE_RULES)[number]

/** What the profile always or never translates; languages as tags, sites as hosts. */
export interface TranslateRules { always: string[]; never: string[]; sites: string[] }

export const readingIpc = {
  'reader.toggle': defineCommand({ input: optionalTab(), allow: PAGE_SURFACES }),
  'reader.openLook': defineCommand({ input: z.object({ anchor: rect() }).strict(), allow: PAGE_SURFACES }),
  'translate.open': defineCommand({ input: z.object({ anchor: rect() }).strict(), allow: PAGE_SURFACES }),
  'translate.start': defineCommand({ input: z.object({ tabId: id(), source: language().optional(), target: language().optional() }).strict(), allow: ['overlay'] }),
  'translate.showOriginal': defineCommand({ input: z.object({ tabId: id() }).strict(), allow: ['overlay'] }),
  'translate.setRule': defineCommand({ input: z.object({ tabId: id(), rule: z.enum(TRANSLATE_RULES), on: z.boolean() }).strict(), allow: ['overlay'] }),
  /** The languages this Mac's macOS translates; empty before macOS 26. */
  'translate.languages': defineCommand({ input: z.object({}).strict(), output: out<{ languages: string[] }>(), allow: ['overlay', 'internal:settings'] }),
  'translate.openLanguageSettings': defineCommand({ input: z.object({}).strict(), allow: ['overlay', 'internal:settings'] }),
  'translate.rules': defineCommand({ input: z.object({ profileId: id() }).strict(), output: out<TranslateRules>(), allow: SETTINGS }),
  'translate.removeRule': defineCommand({ input: z.object({ profileId: id(), rule: z.enum(TRANSLATE_RULES), value: str(256) }).strict(), allow: SETTINGS })
} as const
