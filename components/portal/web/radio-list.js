// The stations of a .m3u as apps/radio/list.c reads them. A character stands for a byte of the file,
// so a line nobody changes goes back as it came, in any encoding. Each edit makes a new list.
export const MOST = 32
const LINE = 640, SOURCE = 511, NAME = 95, BOM = '\xef\xbb\xbf', INFO = '#EXTINF:'

export const toText = bytes => Array.from(bytes, b => String.fromCharCode(b)).join('')
export const toBytes = text => Uint8Array.from(text, c => c.charCodeAt(0))
export const shown = text => new TextDecoder().decode(toBytes(text))
const typed = s => toText(new TextEncoder().encode(s.replace(/[\0-\x1f\x7f]+/g, ' ').trim()))

// What Radio sees of a line: nothing when it is too long.
const read = line => line.replace(/\n$/, '').length > LINE ? '#' : clean(line)
const clean = line => trim(line.replace(BOM, (b, at) => at ? b : '')).replace(/[\0-\x1f\x7f]/g, ' ')
const trim = s => s.replace(/^[\0- ]+/, '').replace(/[\0- ]+$/, '')
const good = s => /^https?:\/\/[^/:?#]/.test(s) && s.length <= SOURCE && !s.includes(' ')
const size = lines => lines.join('').length

// After the first comma outside quotes comes the name.
function comma(line) {
  let quoted = false
  for (let i = line.indexOf(INFO); i < line.length; i++) {
    if (line[i] === ',' && !quoted) return i + 1
    if (line[i] === '"') quoted = !quoted
  }
  return quoted ? -2 : -1
}

let ids = 0
function station(lines, id = ++ids, at = lines.findLastIndex(l => read(l).startsWith(INFO))) {
  const s = at < 0 ? '' : clean(lines[at]), from = comma(s)
  return { id, lines, at, name: from < 0 ? '' : trim(s.slice(from)), source: clean(lines.at(-1)) }
}

// `parts` are the stations, each with its lines from #EXTINF to the address, and the lines between them.
export function parse(text) {
  const bom = text.startsWith(BOM) && !text.startsWith(BOM + BOM) ? BOM : '', parts = []
  let open = []
  for (const line of text.slice(bom.length).match(/[^\n]*\n|[^\n]+$/g) ?? []) {
    const s = read(line), entry = s && s[0] !== '#'
    open.push(line)
    if (entry && good(s)) parts.push(station(open))
    else if (entry || !read(open[0]).startsWith(INFO)) parts.push({ lines: open })
    else continue
    open = []
  }
  if (open.length) parts.push({ lines: open })
  return { bom, parts, eol: text.includes('\r\n') ? '\r\n' : '\n' }
}

// Only the last line of the file may go without its end. A mark that came along with a moved line
// would be a second one at the start, and Radio skips one.
const ended = (lines, eol) => lines.map(l => l.endsWith('\n') ? l : l + eol)
export function write({ bom, parts, eol }) {
  const lines = parts.flatMap(p => p.lines)
  const text = ended(lines.slice(0, -1), eol).join('') + (lines.at(-1) ?? '')
  return bom && text.startsWith(BOM) ? text : bom + text
}

export const stations = list => list.parts.filter(p => p.id)
// A long name is cut between characters, and the server stands for a missing one.
export function title({ name, source }) {
  const s = name || /^https?:\/\/([^/:?#]*)|/.exec(source)[1] || ''
  let n = NAME
  while (n && s.length > NAME && (s.charCodeAt(n) & 0xc0) === 0x80) n--
  return s.slice(0, n)
}

// The text that says why Radio would not take a station, or nothing.
export function problem(s) {
  if (s.source.length <= SOURCE && !good(s.source)) return 'radioBad'
  const [one, more] = parse(ended(s.lines, '\n').join('')).parts
  return !more && one.source === s.source && one.name === s.name ? '' : 'radioLong'
}

// How many stations Radio takes: 32, 4096 bytes of texts and 64 KB of the file.
export function fits(list) {
  let texts = 0, at = list.bom.length, count = 0
  for (const p of list.parts) {
    at += size(p.lines)
    if (!p.id) continue
    texts += p.source.length + title(p).length + 2
    if (count === MOST || texts > 4096 || at > 65536) break
    count++
  }
  return count
}

export function add(list) {
  const parts = list.parts.length ? [...list.parts] : [{ lines: ['#EXTM3U' + list.eol] }]
  const made = station([INFO + '-1,' + list.eol, list.eol])
  parts.splice(parts.findLastIndex(p => p.id) + 1 || parts.length, 0, made)
  return [{ ...list, parts }, made.id]
}
export const remove = (list, id) => ({ ...list, parts: list.parts.filter(p => p.id !== id) })

// Makes it station number `to`. The lines between the stations stay where they are.
export function move(list, id, to) {
  const all = stations(list), from = all.findIndex(s => s.id === id)
  if (!all[to] || from === to || from < 0) return list
  all.splice(to, 0, ...all.splice(from, 1))
  return { ...list, parts: list.parts.map(p => p.id ? all.shift() : p) }
}

// Only the text after the comma and the address change, not the attributes of other programs.
export function change(list, id, { name, source }) {
  const swap = (s, to) => s.replace(/^([\0- ]*)([^]*?)([\0- ]*)$/, (_, a, old, end) => old ? a + to + end : to + a)
  return { ...list, parts: list.parts.map(p => {
    if (p.id !== id) return p
    const lines = [...p.lines], last = lines.length - 1
    let at = p.at
    if (name !== undefined && typed(name) !== p.name) {
      const line = lines[at], from = line && comma(line)
      if (!line) lines.splice(at = last, 0, INFO + '-1,' + typed(name) + list.eol)
      else lines[at] = from < 0 ? swap(line, trim(line) + (from < -1 ? '",' : ',') + typed(name)) : line.slice(0, from) + swap(line.slice(from), typed(name))
    }
    if (source !== undefined && (source = typed(source).replace(/^https?:/i, s => s.toLowerCase())) !== p.source)
      lines.push(lines.pop().replace(/^(\xef\xbb\xbf)?([^]*)/, (_, b = '', s) => b + swap(s, source)))
    return station(lines, id, at)
  }) }
}

// The colour of a cover Radio draws for a station it knows, or of the letter it shows for another.
const KNOWN = 'rmffm ff9a3c radiozet 1b2a5c radioeska 7a2c8f voxfm ffc83d antyradio 3b4458 radio357 f2e3cf radionowyswiat 40307a zloteprzeboje 123f4a heart 5bb8a8 capital ff7e5f heart80s 2d1b55 radiox ff6a2b classicfm 7a1e3a lbc 2f5bd3 bbcworldservice 16507a kexp 8fa9b8 radioparadise f66d69 fip ff4784 deutschlandfunk 153ea1 wbezchicago 5434a4'.split(' ')
const LETTERS = ['c8553d', 'd9822b', 'b8921c', '4f9a5a', '2f8f9d', '3a63c9', '7a4fc9', 'b8487f']
export function colour(name) {
  let key = '', hash = 0
  for (let c of name.toLowerCase()) {
    c = 'aceln'['ąćęłń'.indexOf(c)] ?? 'oszzе'['óśźżё'.indexOf(c)] ?? c
    if (!/[0-9a-zа-я]/.test(c)) continue
    hash = Math.imul(hash, 31) + (c < 'а' ? c.charCodeAt(0) : c.charCodeAt(0) - 0x3b0) >>> 0
    key += c
  }
  const at = KNOWN.indexOf(key)
  return '#' + (at < 0 || at % 2 ? LETTERS[hash % 8] : KNOWN[at + 1])
}
