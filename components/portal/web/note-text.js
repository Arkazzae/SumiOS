import { fold } from './i18n.js'

// The card stores plain text. Offsets below are UTF-16 indices, like a textarea's selection.
export const NOTE_LIMIT = 32 * 1024 // apps/notes/app.c, TEXT_MAX
export const BOX = /^- \[([ xX])\] (.*)$/
const prefix = line => BOX.test(line) ? line.slice(0, 6) : line.startsWith('- ') ? '- ' : ''
const lineStart = (value, at) => at ? value.lastIndexOf('\n', at - 1) + 1 : 0

// Change whole selected lines, excluding a following line when the selection ends at its start.
// Return a single replacement so the browser can undo the operation in one step.
export function listEdit(value, start, end, kind) {
  const from = lineStart(value, start)
  let to = value.indexOf('\n', end > start ? end - 1 : end)
  if (to < 0) to = value.length
  const lines = value.slice(from, to).split('\n')
  const prefixes = lines.map(prefix)
  const remove = prefixes.every(p => kind === 'bullet' ? p === '- ' : p.length === 6)
  const check = !prefixes.every(p => p[3]?.toLowerCase() === 'x')
  const results = lines.map((line, i) => {
    const p = prefixes[i]
    let next = ''
    if (kind === 'tick') next = check ? '- [x] ' : '- [ ] '
    else if (!remove) next = kind === 'bullet' ? '- ' : p.length === 6 ? p : '- [ ] '
    return next + line.slice(p.length)
  })
  const text = results.join('\n')
  const caret = from + results[0].length - lines[0].length + Math.max(prefixes[0].length, start - from)
  return { from, to, text, start: start === end ? caret : from, end: start === end ? caret : from + text.length }
}

// Enter continues a list, and a second Enter exits it. Backspace removes the whole marker.
export function listKey(value, at, key) {
  const from = lineStart(value, at)
  const to = value.indexOf('\n', at)
  const line = value.slice(from, to < 0 ? undefined : to)
  const p = prefix(line)
  if (!p || at < from + p.length) return
  if (key === 'Backspace' && at !== from + p.length) return
  if (key === 'Backspace' || !line.slice(p.length).trim()) return { from, to: from + p.length, text: '' }
  if (key === 'Enter') return { from: at, to: at, text: p === '- ' ? '\n- ' : '\n- [ ] ' }
}

export function taskCount(value) {
  let done = 0, total = 0
  for (const match of value.matchAll(/^- \[([ xX])\] /gm)) {
    total++
    if (match[1] !== ' ') done++
  }
  return { done, total }
}

// Include some context when the hit is farther down a note.
export function snippet(value, query) {
  const lines = value.split('\n')
  const line = lines.find(s => query && fold(s).includes(query)) ?? lines.find(s => s.trim()) ?? ''
  const plain = line.slice(prefix(line).length).trim()
  const hit = query ? fold(plain).indexOf(query) : -1
  if (hit < 18) return plain
  const start = Math.max(hit - 12, plain.lastIndexOf(' ', hit - 1) + 1)
  return '…' + plain.slice(start)
}
