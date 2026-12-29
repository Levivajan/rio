// A sentence with a link or bold words in it is several text nodes. Translated one by one, its words come in the wrong
// order; translated as one string, nobody says which words are the link. So the translator gets both: the whole sentence,
// and each marked part of it. Where a part's translation stands in the sentence's, the link goes there. Where it
// doesn't, or stands there twice, the parts are translated one by one as before.

/** One text node of a sentence. `known`: what its words became. */
export interface Part { text: string; marked: boolean; known?: string }

const WORD = /[\p{L}\p{N}]/u
/** Scripts that put no space between words: a match inside a row of letters is a match. */
const UNSPACED = /[\p{Script=Han}\p{Script=Hiragana}\p{Script=Katakana}\p{Script=Thai}\p{Script=Lao}\p{Script=Khmer}\p{Script=Myanmar}]/u

export const squeeze = (text: string): string => text.replace(/\s+/g, ' ')

function cuts(before: string, after: string): boolean {
  return WORD.test(before) && WORD.test(after) && !UNSPACED.test(before) && !UNSPACED.test(after)
}

/** Where `words` stands in `text` from `from` on, as whole words; -1 when it isn't there or stands there twice. */
function place(text: string, words: string, from: number): number {
  let at = -1
  for (let i = text.indexOf(words, from); i >= 0; i = text.indexOf(words, i + 1)) {
    const end = i + words.length
    if (cuts(text.charAt(i - 1), text.charAt(i)) || cuts(text.charAt(end - 1), text.charAt(end))) continue
    if (at >= 0) return -1
    at = i
  }
  return at
}

/** `whole` cut into one string per part, null when it can't be: every marked part's words have to stand in it, in the
 * order they have in the page. */
export function fit(parts: readonly Part[], whole: string): string[] | null {
  const text = squeeze(whole).trim()
  const lower = text.toLowerCase()
  const caseless = lower.length === text.length
  const out = parts.map(() => '')
  let pos = 0
  let glue = -1
  let last = -1
  const put = (index: number, words: string) => {
    out[index] = (out[index] ?? '') + words
  }
  for (const [i, part] of parts.entries()) {
    const words = squeeze(part.known ?? part.text).trim()
    if (!part.marked || !words) {
      if (glue < 0) glue = i
      continue
    }
    let at = place(text, words, pos)
    // "The report" is "the report" inside a sentence.
    if (at < 0 && caseless) at = place(lower, words.toLowerCase(), pos)
    if (at < 0) return null
    const gap = text.slice(pos, at)
    if (glue >= 0) put(glue, gap)
    else if (WORD.test(gap)) return null
    else put(last >= 0 ? last : i, gap)
    pos = at + words.length
    put(i, text.slice(at, pos))
    glue = -1
    last = i
  }
  const tail = text.slice(pos)
  if (glue >= 0) put(glue, tail)
  else if (WORD.test(tail)) return null
  else if (last >= 0) put(last, tail)
  return out
}

const RTL = new Set(['ar', 'arc', 'ckb', 'dv', 'fa', 'he', 'iw', 'ji', 'nqo', 'ps', 'sd', 'syr', 'ug', 'ur', 'yi'])

export const directionOf = (language: string): 'rtl' | 'ltr' => (RTL.has(language.toLowerCase().split(/[-_]/)[0] ?? '') ? 'rtl' : 'ltr')
