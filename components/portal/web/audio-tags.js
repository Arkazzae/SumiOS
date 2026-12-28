// Title, artist and length from the start of an MP3, and what the Music app takes from /music.
const NAMES = { TIT2: 'title', TT2: 'title', TPE1: 'artist', TP1: 'artist' }
const big = (b, at, n) => { let v = 0; for (let i = 0; i < n; i++) v = v * 256 + b[at + i]; return v }
const safe = (b, at) => (b[at] & 127) * 2097152 + (b[at + 1] & 127) * 16384 + (b[at + 2] & 127) * 128 + (b[at + 3] & 127)
const word = (b, at, n) => String.fromCharCode(...b.subarray(at, at + n))
// Tags may hide every FF 00 as FF, so that a player does not take them for sound.
const plain = b => b.filter((v, i) => v || !i || b[i - 1] !== 255)

function words(b) {
  const label = ['windows-1252', b[1] === 254 ? 'utf-16be' : 'utf-16', 'utf-16be', 'utf-8'][b[0]]
  return label ? new TextDecoder(label).decode(b.subarray(1)).replace(/^\ufeff/, '').split('\0')[0].trim() : ''
}

function frames(b, version, found) {
  const old = version === 2, head = old ? 6 : 10
  for (let at = 0; at + head <= b.length && b[at];) {
    const id = word(b, at, old ? 3 : 4), key = NAMES[id], from = at + head
    const size = old ? big(b, at + 3, 3) : version === 4 ? safe(b, at + 4) : big(b, at + 4, 4)
    if (from + size > b.length) return
    if (key || id === 'TLEN' || id === 'TLE') {
      const flags = old ? 0 : b[at + 9]
      let data = b.subarray(from, from + size)
      if (version === 4 && flags & 1) data = data.subarray(4)
      if (version === 4 && flags & 2) data = plain(data)
      // Packed and encrypted frames stay unread.
      const text = flags & (version === 4 ? 12 : 192) ? '' : words(data)
      if (key) found[key] ||= text
      else found.told = Number(text) / 1000 || 0
    }
    at = from + size
  }
}

const RATES = { 3: [0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320], 2: [0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160] }
// The header of a frame of layer III: its bytes, its seconds and where a table of the whole file would be.
function frame(b, at) {
  const kind = b[at + 1] >> 3 & 3, kbit = RATES[kind === 3 ? 3 : 2][b[at + 2] >> 4], rate = [44100, 48000, 32000][b[at + 2] >> 2 & 3]
  if (b[at] !== 255 || b[at + 1] >> 5 !== 7 || kind === 1 || (b[at + 1] >> 1 & 3) !== 1 || !kbit || !rate) return
  const hz = rate / [4, 0, 2, 1][kind], samples = kind === 3 ? 1152 : 576, mono = b[at + 3] >> 6 === 3
  return { size: Math.floor(samples * kbit * 125 / hz) + (b[at + 2] >> 1 & 1), seconds: samples / hz,
    table: at + 4 + (kind === 3 ? mono ? 17 : 32 : mono ? 9 : 17) }
}

function length(b, from, size) {
  let at = from, first
  for (const end = Math.min(b.length - 4, from + 4096); at < end; at++) {
    first = frame(b, at)
    if (first && (at + first.size + 4 > b.length || frame(b, at + first.size))) break
    first = null
  }
  if (!first) return 0
  const name = word(b, first.table, 4), other = word(b, at + 36, 4) === 'VBRI'
  if (name === 'Xing' || name === 'Info' ? b[first.table + 7] & 1 : other)
    return big(b, other ? at + 50 : first.table + 8, 4) * first.seconds
  // Without a table the frames that came stand for the rest.
  let bytes = 0, seconds = 0
  for (let next = at, f; (f = next + 4 < b.length && frame(b, next)); next += f.size) {
    bytes += f.size
    seconds += f.seconds
  }
  return (size - at) / bytes * seconds
}

// `b` is the start of a file of `size` bytes. `need` says how many bytes would tell everything.
export function tagsOf(b, size) {
  const found = { title: '', artist: '', told: 0 }
  let from = 0
  if (b.length >= 10 && word(b, 0, 3) === 'ID3' && b[3] > 1 && b[3] < 5) {
    const end = 10 + safe(b, 6), version = b[3]
    from = end + (b[5] & 16 ? 10 : 0)
    let tag = b.subarray(10, end)
    if (b[5] & 128 && version < 4) tag = plain(tag)
    if (b[5] & 64 && version > 2) tag = tag.subarray(version === 4 ? safe(tag, 0) : 4 + big(tag, 0, 4))
    frames(tag, version, found)
  }
  const { told, ...rest } = found, need = Math.min(size, from + 6144)
  return { ...rest, need, seconds: Math.round(b.length >= need ? length(b, from, size) || told : told) }
}

const bytes = s => new TextEncoder().encode(s).length
export const isSong = name => /^[^.].*\.mp3$/i.test(name)
export const COVER = 18432 // cover.565, 96 x 96 pixels of 16 bits.

// A folder is an album, named "Artist - Title". The songs beside the folders are the last one.
export function album(folder) {
  const at = folder.indexOf(' - ')
  return { folder, path: folder ? '/music/' + folder : '/music', artist: at < 0 ? '' : folder.slice(0, at), title: at < 0 ? folder : folder.slice(at + 3) }
}
export function albums(entries) {
  let count = 0
  const all = entries.filter(e => e.dir && e.name[0] !== '.').map(e => {
    const fits = bytes(e.name) < 132 && count < 27
    count += fits
    return { ...album(e.name), fits }
  })
  if (entries.some(e => !e.dir && isSong(e.name))) all.push({ ...album(''), fits: true })
  return all
}

// Music lists a file by its name, the first 32 and as many as their texts leave room for.
export function songs(entries, { path, artist, folder }) {
  let count = 0, used = 0, by = folder && artist || 'MP3'
  while (bytes(by) > 95) by = [...by].slice(0, -1).join('')
  return entries.filter(e => !e.dir && isSong(e.name)).map(e => {
    const name = e.name.slice(0, -4), source = bytes(path + '/' + e.name), next = used + bytes(name) + 1 + source + 1 + bytes(by) + 1
    const fits = count < 32 && source <= 511 && next <= 4096
    if (fits) { count++; used = next }
    return { file: e.name, path: path + '/' + e.name, name, size: e.size, time: e.time, fits }
  })
}
