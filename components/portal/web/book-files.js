// Books as apps/reader knows them: what it keeps about each one in /books/.reader, and the title,
// the author and the cover inside an EPUB. An EPUB is a ZIP, of which only those few parts are read.
export const SHELF_MAX = 256, TEXT_MAX = 32 << 20
const PART_MAX = 8 << 20 // A few KB of a ZIP can grow to gigabytes.
export const COVER_W = 76, COVER_H = 107
export const isBook = name => /^[^.].*\.(epub|txt)$/i.test(name)
export const isEpub = name => /\.epub$/i.test(name)

function fnv(bytes) {
  let hash = 2166136261
  for (const byte of bytes) hash = Math.imul(hash ^ byte, 16777619)
  return hash >>> 0
}
const utf8 = s => new TextEncoder().encode(s)
const view = bytes => new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength)
const words = bytes => new TextDecoder().decode(bytes)
const check = (bytes, from, to) => (fnv(bytes.subarray(from, to)) ^ 0x5EED) >>> 0
export const bookId = name => fnv(utf8(name))
export const bookFolder = id => '/books/.reader/' + id.toString(16).padStart(8, '0')
export const titleOf = name => name.replace(/\.[^.]*$/, '').replaceAll('_', ' ')

// The order of the shelf and how far each book was read, in thousandths. Null when never opened.
export function parseShelf(bytes) {
  const books = new Map()
  if (bytes.length < 8 || bytes[0] !== 1) return books
  const data = view(bytes), end = 8 + 28 * data.getUint16(2, true)
  if (end > bytes.length || check(bytes, 8, end) !== data.getUint32(4, true)) return books
  for (let at = 8; at < end; at += 28) {
    const read = data.getUint16(at + 10, true)
    books.set(data.getUint32(at, true), { recent: data.getUint32(at + 4, true), read: read > 1000 ? null : read })
  }
  return books
}

// What the app found out about a book, if it is about a file of this size.
export function parseInfo(bytes, size) {
  if (bytes.length !== 220 || ![2, 3].includes(bytes[0])) return null
  const data = view(bytes), text = (at, n) => words(bytes.subarray(at, at + n)).split('\0', 1)[0]
  if (check(bytes, 0, 216) !== data.getUint32(216, true) || data.getUint32(4, true) !== size) return null
  return { title: text(22, 128), author: text(150, 64), trouble: ['', 'broken', 'locked'][bytes[2]] ?? '',
    cover: ['unknown', 'made', 'none'][bytes[3]] ?? 'unknown' }
}

// A cover the app made: rows of RGB565.
export function coverPixels(bytes) {
  const out = new Uint8ClampedArray(COVER_W * COVER_H * 4), data = view(bytes)
  if (bytes.length !== COVER_W * COVER_H * 2) return null
  for (let i = 0; i < COVER_W * COVER_H; i++) {
    const c = data.getUint16(2 * i, true), r = c >> 11, g = c >> 5 & 63, b = c & 31
    out.set([r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2, 255], 4 * i)
  }
  return out
}
// The app's flat colours for a book without a cover, chosen by its title.
export const coverColour = title => '#' + ['8c2f28', '2f5d50', '34506e', '7a5c1e', '5b3a66', '6e4a2f', '3f5e2a', '6a2e48'][bookId(title) % 8]

// --- EPUB ---

const slice = async (file, from, to) => new Uint8Array(await file.slice(from, to).arrayBuffer())

// The parts of a ZIP by name, from its directory at the end. `file` is a Blob, read in pieces.
async function openZip(file) {
  const tail = await slice(file, Math.max(0, file.size - 65557), file.size), last = view(tail)
  let at = tail.length - 22
  while (at >= 0 && last.getUint32(at, true) !== 0x06054b50) at--
  if (at < 0) throw Error('zip')
  const start = last.getUint32(at + 16, true)
  const list = await slice(file, start, start + last.getUint32(at + 12, true)), data = view(list), parts = new Map()
  for (let at = 0; at + 46 <= list.length && data.getUint32(at, true) === 0x02014b50;) {
    const name = data.getUint16(at + 28, true)
    parts.set(words(list.subarray(at + 46, at + 46 + name)), { locked: data.getUint16(at + 8, true) & 1,
      method: data.getUint16(at + 10, true), packed: data.getUint32(at + 20, true), at: data.getUint32(at + 42, true) })
    at += 46 + name + data.getUint16(at + 30, true) + data.getUint16(at + 32, true)
  }
  return async name => {
    const part = parts.get(name)
    if (!part) return null
    if (part.locked) throw Error('locked')
    const head = view(await slice(file, part.at, part.at + 30))
    const from = part.at + 30 + head.getUint16(26, true) + head.getUint16(28, true), body = file.slice(from, from + part.packed)
    if (part.method !== 8) return part.method || part.packed > PART_MAX ? null : new Uint8Array(await body.arrayBuffer())
    const pieces = [], reader = body.stream().pipeThrough(new DecompressionStream('deflate-raw')).getReader()
    for (let size = 0, piece; !(piece = await reader.read()).done;) {
      pieces.push(piece.value)
      if ((size += piece.value.length) > PART_MAX) { reader.cancel().catch(() => {}); return null }
    }
    return new Uint8Array(await new Blob(pieces).arrayBuffer())
  }
}

const NAMED = { amp: '&', lt: '<', gt: '>', quot: '"', apos: "'" }
const plain = s => s.replace(/<!\[CDATA\[([^]*?)\]\]>|<[^>]*>/g, '$1').replace(/&(?:#x([\da-f]{1,6})|#(\d{1,7})|(\w+));/gi, (all, hex, ten, name) => {
  const code = hex ? parseInt(hex, 16) : Number(ten)
  return name ? NAMED[name] ?? all : code <= 0x10ffff ? String.fromCodePoint(code) : ''
}).replace(/\s+/g, ' ').trim()
const xml = bytes => bytes ? words(bytes).replace(/<!--[^]*?-->/g, '') : ''
// The attributes of each element of this name, whatever its prefix.
const tags = (s, name) => [...s.matchAll(new RegExp(`<(?:[\\w.-]+:)?${name}(\\s(?:"[^"]*"|'[^']*'|[^'">])*)>`, 'gi'))].map(([, inside]) =>
  Object.fromEntries([...inside.matchAll(/([\w:.-]+)\s*=\s*(?:"([^"]*)"|'([^']*)')/g)].map(m => [m[1].toLowerCase(), plain(m[2] ?? m[3])])))
const inside = (s, name) => plain(new RegExp(`<((?:[\\w.-]+:)?${name})(?:\\s[^>]*)?>([^]*?)</\\1\\s*>`, 'i').exec(s)?.[2] ?? '')

// A link of the package file as a name in the ZIP.
function resolve(from, href) {
  const path = href.startsWith('/') ? [] : from.split('/').slice(0, -1)
  let name = href.split(/[?#]/, 1)[0]
  try { name = decodeURIComponent(name) } catch {}
  for (const step of name.split('/')) {
    if (step === '..') path.pop()
    else if (step && step !== '.') path.push(step)
  }
  return path.join('/')
}

// The title, the author and the cover of an EPUB, and why the app could not open it.
export async function readEpub(file) {
  const book = { title: '', author: '', trouble: '', cover: null }
  try {
    const part = await openZip(file)
    const root = tags(xml(await part('META-INF/container.xml')), 'rootfile')[0]?.['full-path']
    const pack = root && xml(await part(root))
    if (!pack) throw Error('package')
    book.title = inside(pack, 'title')
    book.author = inside(pack, 'creator')
    // Fonts are often scrambled in open books. Only text that is locks one.
    if (tags(xml(await part('META-INF/encryption.xml')), 'cipherreference').some(({ uri = '' }) => /\.(xhtml|html?|opf)$/i.test(uri))) book.trouble = 'locked'
    const id = tags(pack, 'meta').findLast(m => m.name === 'cover')?.content
    const cover = tags(pack, 'item').findLast(i => /^image\/(jpe?g|png)$/.test(i['media-type']) && i.href &&
      ((id && i.id === id) || /(^|\s)cover-image(\s|$)/.test(i.properties)))
    const picture = cover && await part(resolve(root, cover.href)).catch(() => null)
    if (picture) book.cover = new Blob([picture], { type: cover['media-type'].replace('jpg', 'jpeg') })
  } catch (e) {
    book.trouble = e.message === 'locked' ? 'locked' : 'broken'
  }
  return book
}
