// Decks of flashcards by the rules of apps/flashcards: UTF-8 lines of a question, a tab and an
// answer. The app refuses the whole deck for one line it cannot use, so that has to be known
// before saving.
export const SIZE_MAX = 30720, CARDS_MAX = 256, FILES_MAX = 32

export const newCard = (q = '', a = '') => ({ before: '', q, a, end: null })
// A line with a tab alone is not an empty card: the app refuses the deck for it.
export const isEmpty = card => !card.q && !card.a && !card.tab
export const isHalf = card => !isEmpty(card) && !(card.q && card.a)

// `before` is the empty lines above a card and `end` is whatever the app skips after its answer.
// Together they give back the same bytes. Returns null for a file the app cannot read as text.
export function parseDeck(bytes) {
  let s
  try { s = new TextDecoder('utf-8', { fatal: true, ignoreBOM: true }).decode(bytes) } catch { return null }
  if (/[\0-\x08\x0b\x0c\x0e-\x1f]/.test(s)) return null
  const bom = s.startsWith('\ufeff') ? '\ufeff' : '', cards = []
  let before = ''
  for (const line of s.slice(bom.length).match(/[^\n]*\n|[^\n]+$/g) ?? []) {
    const text = line.split(/[\r\n]/, 1)[0]
    if (!text) { before += line; continue }
    const tab = text.indexOf('\t')
    cards.push({ before, q: tab < 0 ? text : text.slice(0, tab), a: tab < 0 ? '' : text.slice(tab + 1), tab: text === '\t', end: line.slice(text.length) })
    before = ''
  }
  return { bom, cards, tail: before, eol: /\r?\n/.exec(s)?.[0] ?? '\n' }
}

// Cards left empty are not written. A new one gets the line end of the others.
export function writeDeck({ bom, cards, tail, eol }) {
  const full = cards.filter(card => !isEmpty(card))
  return bom + full.map(({ before, q, a, end }, i) => before + q + '\t' + a + (end ?? eol) +
    (end === null || end.includes('\n') || (i === full.length - 1 && !tail) ? '' : eol)).join('') + tail
}

// What the app would say: how much of its limits is used and the first card with one side only.
export function checkDeck(deck) {
  const count = deck.cards.filter(card => !isEmpty(card)).length
  const size = new TextEncoder().encode(writeDeck(deck)).length
  const half = deck.cards.findIndex(isHalf)
  return { count, size, half, ok: count > 0 && count <= CARDS_MAX && size <= SIZE_MAX && half < 0 }
}

// One side of a card as it can be typed: a line, and no tab, which would end the question.
export const oneLine = s => s.replace(/\r\n?|[\n\t]/g, ' ').replace(/[\0-\x1f]/g, '')

// Rows copied from a spreadsheet. Cells with a line break or a quote come in quotes.
export function parseRows(text) {
  const rows = [[]], cell = /(?:"((?:[^"]|"")*)"(?=[\t\r\n]|$)|([^\t\r\n]*))(\t|\r\n?|\n|$)/y
  while (cell.lastIndex < text.length) {
    const [, quoted, plain, after] = cell.exec(text)
    rows.at(-1).push(oneLine(quoted === undefined ? plain : quoted.replaceAll('""', '"')).trim())
    if (after && after !== '\t') rows.push([])
  }
  return rows.filter(row => row.some(Boolean))
}
