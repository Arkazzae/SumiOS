// Quiet made-up tracks, sleeves and recordings for the card of the mock. Nothing here is a recording.

// One frame of MPEG-2 layer III, 24 kHz mono at 8 kbit/s: 24 bytes for 24 ms. A few lines of the spectrum sound.
function frame(notes, gain) {
  let bits = ''
  const put = (v, n) => { bits += v.toString(2).padStart(n, '0') }
  const lines = Math.max(0, ...notes) + 1, quads = Math.ceil(lines / 4)
  let sound = ''
  for (let q = 0; q < quads && notes.length; q++) {
    const on = [0, 1, 2, 3].map(i => notes.includes(q * 4 + i))
    sound += on.map(v => v ? '0' : '1').join('') + on.filter(Boolean).map(() => '0').join('')
  }
  put(0xfff3, 16); put(0x14, 8); put(0xc4, 8)
  put(0, 9); put(sound.length, 12); put(0, 9); put(gain, 8); put(0, 9 + 1 + 15 + 4 + 3 + 1); put(1, 1)
  bits = (bits + sound).padEnd(192, '0')
  return Buffer.from(bits.match(/.{8}/g).map(b => parseInt(b, 2)))
}
// Lines of the spectrum are 21 Hz apart, so these are nearly a scale.
const SCALE = [10, 12, 13, 15, 17, 20, 23, 26]
export function mp3(seconds, seed = 1, tag = Buffer.alloc(0)) {
  const out = [tag], count = Math.round(seconds / .024), made = new Map()
  for (let i = 0; i < count; i++) {
    const beat = Math.floor(i / 16), root = SCALE[(beat * seed * 3 + (beat >> 3) * 5 + seed) % 8], step = i % 16
    const key = root * 100 + step
    if (!made.has(key)) made.set(key, frame([root, root * 2 - 1], 178 - step))
    out.push(made.get(key))
  }
  return Buffer.concat(out)
}

const synchsafe = n => [n >> 21 & 127, n >> 14 & 127, n >> 7 & 127, n & 127]
// An ID3 tag of version 2, 3 or 4 with a title and an artist.
export function id3(version, title, artist, extra = Buffer.alloc(0)) {
  const text = s => version === 4 ? Buffer.concat([Buffer.from([3]), Buffer.from(s)])
    : version === 3 ? Buffer.concat([Buffer.from([1, 255, 254]), Buffer.from(s, 'utf16le')]) : Buffer.concat([Buffer.from([0]), Buffer.from(s, 'latin1')])
  const field = (id, data) => {
    const n = data.length
    return Buffer.concat([Buffer.from(id), Buffer.from(version === 2 ? [n >> 16, n >> 8 & 255, n & 255]
      : version === 3 ? [0, n >> 16, n >> 8 & 255, n & 255, 0, 0] : [...synchsafe(n), 0, 0]), data])
  }
  const [T, A] = version === 2 ? ['TT2', 'TP1'] : ['TIT2', 'TPE1']
  const body = Buffer.concat([extra, field(T, text(title)), field(A, text(artist)), Buffer.alloc(64)])
  return Buffer.concat([Buffer.from([...Buffer.from('ID3'), version, 0, 0, ...synchsafe(body.length)]), body])
}

// The sleeve as Music reads it: 96 x 96 pixels, RGB565, low byte first.
function sleeve(paint) {
  const out = Buffer.alloc(96 * 96 * 2)
  for (let y = 0; y < 96; y++) for (let x = 0; x < 96; x++) {
    const c = paint(x, y)
    out.writeUInt16LE((c >> 19 & 31) << 11 | (c >> 10 & 63) << 5 | c >> 3 & 31, (y * 96 + x) * 2)
  }
  return out
}
const TIDE = [0xf4d7a1, 0xe7a977, 0x5c8f9a, 0x2f6275, 0x173d52]
const tide = sleeve((x, y) => (x - 62) ** 2 + (y - 27) ** 2 < 150 ? 0xe2573f
  : TIDE[Math.max(0, Math.min(4, Math.floor((y - 18 + 5 * Math.sin(x / 11 + y / 30)) / 15)))])
const spit = sleeve((x, y) => y > 70 - x * .45 && y < 78 - x * .32 ? 0xf2e6c9 : y < 34 - x * .2 ? 0xd9e4e2 : (x + y * 3) % 17 < 2 ? 0x4f9c94 : 0x2e7f7b)

// The WAV of Recorder: 11,025 Hz, mono, 16 bits. A low murmur with pauses, as of someone speaking far away.
export function wav(seconds, seed = 1) {
  const count = Math.round(seconds * 11025), out = Buffer.alloc(44 + count * 2)
  out.write('RIFF', 0); out.writeUInt32LE(36 + count * 2, 4); out.write('WAVEfmt ', 8)
  out.writeUInt32LE(16, 16); out.writeUInt16LE(1, 20); out.writeUInt16LE(1, 22)
  out.writeUInt32LE(11025, 24); out.writeUInt32LE(22050, 28); out.writeUInt16LE(2, 32); out.writeUInt16LE(16, 34)
  out.write('data', 36); out.writeUInt32LE(count * 2, 40)
  for (let i = 0; i < count; i++) {
    const s = i / 11025, loud = Math.max(0, Math.sin(s * 9 + seed)) * Math.max(0, .4 + Math.sin(s * 1.3 * seed))
    out.writeInt16LE(Math.round(260 * loud * (Math.sin(s * 6.283 * (118 + seed * 7)) + .5 * Math.sin(s * 6.283 * (243 + seed * 9)))), 44 + i * 2)
  }
  return out
}

const ALBUMS = [
  ['Nora Vale - Low Tide', 'Nora Vale', 4, tide, [['Low Water', 94], ['Harbour Light', 121], ['Salt on the Window', 87], ['Ferry at Six', 143], ['Home by the Shore Road', 108]]],
  ['Pola K. - Mierzeja', 'Pola K.', 3, spit, [['Wydma', 76], ['Prom do Świbna', 131], ['Żółta łódź', 99], ['Zanim wróci wiatr', 117]]],
  ['Kwartet Podwórkowy - Zima na Grochowie', 'Kwartet Podwórkowy', 3, null, [['Pierwszy śnieg', 82], ['Tramwaj numer trzy', 104], ['Herbata u sąsiadów', 91]]],
]
let music
// Calls `file(path, bytes, minutes since it was written)` for each sound of the sample card.
export function seedSounds(file) {
  music ??= [
    ...ALBUMS.flatMap(([folder, artist, version, cover, songs], a) => [
      ...songs.map(([title, seconds], i) => [`/music/${folder}/0${i + 1} ${title}.mp3`, mp3(seconds, a * 5 + i + 1, id3(version, title, artist)), 60 * 24 * (20 + a * 9)]),
      ...cover ? [[`/music/${folder}/cover.565`, cover, 60 * 24 * (20 + a * 9)]] : []]),
    ['/music/demo z próby.mp3', mp3(48, 4), 60 * 24 * 2],
    ['/music/Night bus, the long way round past the river and back again (kitchen version).mp3',
      mp3(66, 6, id3(2, 'Night Bus, the Long Way Round', 'Nora Vale')), 60 * 24 * 6],
  ]
  for (const [path, data, minutes] of music) file(path, data, minutes)
  for (const [n, seconds, minutes] of [[12, 9, 35], [11, 21, 190], [10, 6, 60 * 25], [8, 14, 60 * 24 * 3 + 95], [7, 4, 60 * 24 * 3 + 240], [3, 27, 60 * 24 * 11]])
    file(`/recordings/S${String(n).padStart(4, '0')}.wav`, wav(seconds, n % 5 + 1), minutes)
}
