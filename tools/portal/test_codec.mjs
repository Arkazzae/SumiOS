// The front's decoder of the live screen and its drawing files, with vectors written by hand.
// Run: node --test tools/portal
import assert from 'node:assert/strict'
import { readFileSync } from 'node:fs'
import { dirname, join, resolve } from 'node:path'
import { test } from 'node:test'
import { fileURLToPath } from 'node:url'
import { decode, encode, HEADER, PALETTE, SIZE } from '../../components/portal/web/bmp.js'
import { constrain, fill, shape, stroke } from '../../components/portal/web/paint-raster.js'
import { fold } from '../../components/portal/web/i18n.js'
import { editorFor, ordered } from '../../components/portal/web/file-view.js'
import { listEdit, listKey, snippet, taskCount } from '../../components/portal/web/note-text.js'
import { apply, H, W } from '../../components/portal/web/codec.js'
import { encodeGroup } from './screen.mjs'
import { accept } from './ws.mjs'

const root = resolve(dirname(fileURLToPath(import.meta.url)), '../..')
const px = v => [v & 255, v >> 8]
const repeat = (n, f) => Array.from({ length: n }, (_, i) => f(i)).flat()
// The 135 pixels of column `x` in a picture of `pixels`, top to bottom.
const column = (pixels, x) => Array.from({ length: H }, (_, y) => pixels[y * W + x])
const blank = () => new Uint16Array(W * H).fill(0xDEAD)

test('Files keeps folders first and sorts numbers inside names without mutating the listing', () => {
  const files = [
    { name: 'file10.txt', dir: false, size: 12, time: 23 },
    { name: 'file2.txt', dir: false, size: 88, time: 16 },
    { name: 'zzz', dir: true, size: 0, time: 0 },
  ]
  const names = (key, reverse) => ordered(files, key, reverse).map(f => f.name)
  assert.deepEqual(names('name', false), ['zzz', 'file2.txt', 'file10.txt'])
  assert.deepEqual(names('size', true), ['zzz', 'file2.txt', 'file10.txt'])
  assert.deepEqual(names('time', true), ['zzz', 'file10.txt', 'file2.txt'])
  assert.equal(files[0].name, 'file10.txt')
})

test('Files only hands off supported documents in their own app folders', () => {
  assert.equal(editorFor('/notes', 'File.txt'), 'notes')
  assert.equal(editorFor('/drawings', 'Paint.bmp'), 'paint')
  assert.equal(editorFor('/drawings', 'photo.jpg'), undefined)
  assert.equal(editorFor('/notes/other', 'File.txt'), undefined)
  assert.equal(editorFor('/', 'File.txt'), undefined)
})

// Each vector fills one column (n = 1, 135 pixels) at x = 7 and ends the frame.
function one(payload) {
  const pixels = blank()
  assert.equal(apply(Uint8Array.from([1, 7, 1, 1, ...payload, 2]), pixels), 1)
  assert.deepEqual(column(pixels, 6), Array(H).fill(0xDEAD), 'the column before stays')
  assert.deepEqual(column(pixels, 8), Array(H).fill(0xDEAD), 'the column after stays')
  return column(pixels, 7)
}

test('a run of 2 is control byte 128', () => {
  const got = one([128, ...px(0x1234), 131, ...px(0xF800), 127, ...repeat(128, i => px(i))])
  assert.deepEqual(got.slice(0, 2), [0x1234, 0x1234])
  assert.deepEqual(got.slice(2, 7), Array(5).fill(0xF800))
  assert.deepEqual(got.slice(7), repeat(128, i => [i]))
})

test('a run of 129 is control byte 255, the longest', () => {
  assert.deepEqual(one([255, ...px(0xABCD), 132, ...px(0x0001)]), [...Array(129).fill(0xABCD), ...Array(6).fill(1)])
})

test('a run of 130 takes two control bytes', () => {
  const got = one([255, ...px(0x07E0), 0, ...px(0x07E0), 131, ...px(0x001F)])
  assert.deepEqual(got, [...Array(130).fill(0x07E0), ...Array(5).fill(0x001F)])
})

test('a literal run of 128 is control byte 127, the longest', () => {
  const got = one([127, ...repeat(128, i => px(i * 3)), 0, ...px(9), 132, ...px(8)])
  assert.deepEqual(got, [...repeat(128, i => [i * 3]), 9, ...Array(6).fill(8)])
})

test('a literal run of 129 takes two control bytes', () => {
  const got = one([127, ...repeat(128, i => px(1000 + i)), 0, ...px(1128), 132, ...px(6000)])
  assert.deepEqual(got, [...repeat(129, i => [1000 + i]), ...Array(6).fill(6000)])
})

test('raw groups, several records in one message, and the end of a frame', () => {
  const pixels = blank()
  const raw = [1, 238, 2, 0, ...repeat(270, i => px(i))]
  assert.equal(apply(Uint8Array.from([...raw, 2, 1, 0, 1, 1, 255, ...px(1), 132, ...px(2), 2]), pixels), 2)
  assert.deepEqual(column(pixels, 238), repeat(135, i => [i]))
  assert.deepEqual(column(pixels, 239), repeat(135, i => [135 + i]))
  assert.equal(pixels[0], 1)
  assert.equal(pixels[134 * W], 2)
  assert.equal(apply(Uint8Array.from([2]), pixels), 1)
})

test('broken messages are refused', () => {
  const pixels = blank()
  for (const bad of [
    [1, 230, 11, 0], // Past column 239.
    [1, 0, 0, 1], // No columns.
    [1, 0, 17, 1], // More than 16.
    [1, 0, 1, 2], // No such format.
    [1, 0, 1, 1, 255, ...px(1)], // Too few pixels.
    [1, 0, 1, 1, 255, ...px(1), 140, ...px(1)], // Too many.
    [1, 0, 1, 0, 1, 2], // Raw and cut short.
    [3],
  ]) assert.equal(apply(Uint8Array.from(bad), pixels), -1, JSON.stringify(bad.slice(0, 6)))
})

test("the mock's encoder and the front's decoder agree", () => {
  let seed = 1
  const random = () => (seed = seed * 1103515245 + 12345 >>> 0) >>> 16
  for (let round = 0; round < 20; round++) {
    const picture = new Uint16Array(W * H)
    for (let i = 0; i < picture.length; i++)
      picture[i] = round % 2 ? random() : (i > 0 && random() % 8 ? picture[i - 1] : random() % 4)
    const shown = blank()
    for (let x = 0; x < W; x += 16) assert.equal(apply(encodeGroup(picture, x, 16), shown), 0)
    assert.deepEqual(shown, picture)
  }
})

// --- Drawings ---

test('Notes converts only selected lines, keeping existing checks and the caret in the text', () => {
  const value = 'A\n- [X] Książki\n- Herbata\nB'
  const change = listEdit(value, 2, value.indexOf('B'), 'box')
  assert.equal(change.text, '- [X] Książki\n- [ ] Herbata')
  assert.equal(value.slice(change.to), '\nB')
  assert.deepEqual(taskCount(change.text), { total: 2, done: 1 })
  assert.equal(listEdit(change.text, 0, change.text.length, 'box').text, 'Książki\nHerbata')
  assert.equal(listEdit(change.text, 0, change.text.length, 'tick').text, '- [x] Książki\n- [x] Herbata')
  assert.equal(listEdit(change.text, 0, 0, 'tick').text, '- [ ] Książki')
  assert.equal(listEdit(value, 3, 3, 'bullet').start, 4)
  assert.equal(listEdit('kot', 2, 2, 'box').start, 8)
  assert.equal(listEdit('a\nb', 1, 1, 'box').text, '- [ ] a')
})

test('Notes continues a task unchecked, exits an empty item, and leaves ordinary text alone', () => {
  assert.deepEqual(listKey('- [x] A', 7, 'Enter'), { from: 7, to: 7, text: '\n- [ ] ' })
  assert.deepEqual(listKey('- A\n- [ ] ', 10, 'Enter'), { from: 4, to: 10, text: '' })
  assert.deepEqual(listKey('- [x] A', 6, 'Backspace'), { from: 0, to: 6, text: '' })
  assert.equal(listKey('- A', 3, 'Enter').text, '\n- ')
  assert.equal(listKey('- A', 3, 'Backspace'), undefined)
  assert.equal(listKey('A', 1, 'Enter'), undefined)
  assert.equal(listKey('A\n- B', 2, 'Enter'), undefined)
})

test('Notes search ignores case and Polish accents and previews the matching line', () => {
  assert.equal(fold('ŁÓDŹ'), 'lodz')
  assert.equal(fold('ЁЛКА Ещё'), 'елка еще')
  assert.equal(fold('Мой'), 'мой')
  assert(!fold('мой').includes(fold('мои')))
  assert.equal(snippet('\n- [x] Książki\nWycieczka do Łodzi', 'lodzi'), 'Wycieczka do Łodzi')
  assert.equal(snippet('\n- [x] Książki\nWycieczka do Łodzi', ''), 'Książki')
})

test('Paint clips strokes at the edges, interpolates sparse points and snaps constrained shapes', () => {
  const pixels = new Uint8Array(W * H)
  const a = { x: 0, y: 0 }, b = { x: 8, y: 2 }
  const pen = { tool: 'pencil', colour: 3, size: 4 }
  stroke(pixels, a, a, pen)
  assert.equal(pixels.filter(Boolean).length, 4)
  const end = constrain(a, b, true)
  assert.deepEqual(end, { x: 8, y: 0 })
  assert.deepEqual(constrain(a, { x: 6, y: 8 }, true), { x: 8, y: 8 })
  assert.deepEqual(constrain({ x: 80, y: 130 }, { x: 20, y: 134 }, false), { x: 76, y: 134 })
  stroke(pixels, a, end, { ...pen, size: 1 })
  assert.deepEqual([...pixels.slice(0, 9)], Array(9).fill(3))
  assert.equal(pixels[W - 1], 0)
})

test('Paint outlines enclose the flood fill and solid ellipses survive a card round trip', () => {
  const pixels = new Uint8Array(W * H)
  const a = { x: 3, y: 5 }, b = { x: 17, y: 19 }, centre = { x: 10, y: 12 }
  const pen = { tool: 'paintRect', colour: 6, size: 1 }
  shape(pixels, b, a, pen)
  fill(pixels, centre, 7)
  assert.equal(pixels.filter(c => c === 7).length, 13 * 13)
  assert.equal(pixels.filter(c => c === 6).length, 4 * 14)
  pixels.fill(1)
  shape(pixels, a, b, { ...pen, tool: 'paintEllipse' })
  fill(pixels, centre, 4)
  assert.equal(pixels[0], 1)
  assert.equal(pixels[centre.y * W + centre.x], 4)
  shape(pixels, a, b, { ...pen, tool: 'paintEllipse', solid: true })
  assert(!pixels.includes(4))
  assert.equal(pixels[5 * W + 3], 1)
  assert.equal(pixels[5 * W + 10], 6)
  assert.deepEqual(decode(encode(pixels)), pixels)
})

test("the header is the one Paint writes, byte for byte", () => {
  const file = encode(new Uint8Array(W * H).fill(1))
  assert.equal(SIZE, 16318)
  assert.equal(file.length, 16318)
  const want = new Uint8Array(HEADER)
  const put32 = (at, v) => { for (let i = 0; i < 4; i++) want[at + i] = v >>> 8 * i & 255 }
  want[0] = 0x42
  want[1] = 0x4d
  put32(2, 16318)
  put32(10, 118)
  put32(14, 40)
  put32(18, 240)
  put32(22, 135)
  want[26] = 1
  want[28] = 4
  put32(34, 16200)
  put32(38, 2835)
  put32(42, 2835)
  put32(46, 16)
  PALETTE.forEach((c, i) => want.set([c & 255, c >> 8 & 255, c >> 16, 0], 54 + i * 4))
  assert.deepEqual(file.subarray(0, HEADER), want)
  // The palette is the one in apps/paint/file.c.
  const c = readFileSync(join(root, 'apps/paint/file.c'), 'utf8')
  const listed = /palette\[COLOURS\] = \{([^}]*)\}/.exec(c)[1].match(/0x[0-9A-F]{6}/g).map(Number)
  assert.deepEqual(listed, PALETTE)
})

test('rows go from the bottom up, the left pixel in the high half', () => {
  const pixels = new Uint8Array(W * H).fill(1)
  pixels[0] = 2 // Top left.
  pixels[1] = 3
  pixels[(H - 1) * W + W - 1] = 7 // Bottom right.
  const file = encode(pixels)
  assert.equal(file[HEADER + (H - 1) * 120], 0x23, 'the top row comes last')
  assert.equal(file[HEADER + 119], 0x17, 'the bottom row comes first')
  assert.deepEqual(decode(file), pixels)
})

test('other programs\' files open with their colours mapped to ours, and others are refused', () => {
  const pixels = Uint8Array.from({ length: W * H }, (_, i) => i % 16)
  const file = encode(pixels)
  // Top-down rows and a palette in another order, nearly our colours.
  const other = new Uint8Array(file)
  new DataView(other.buffer).setInt32(22, -H, true)
  for (let i = 0; i < 16; i++) {
    const c = PALETTE[15 - i]
    other.set([Math.max(0, (c & 255) - 3), c >> 8 & 255, c >> 16, 0], 54 + i * 4)
  }
  for (let y = 0; y < H; y++)
    for (let x = 0; x < W; x += 2)
      other[HEADER + y * 120 + x / 2] = (15 - pixels[y * W + x]) << 4 | 15 - pixels[y * W + x + 1]
  assert.deepEqual(decode(other), pixels)
  const broken = new Uint8Array(file)
  broken[28] = 8
  assert.equal(decode(broken), null)
  assert.equal(decode(file.subarray(0, 1000)), null)
})

test('the WebSocket handshake answers the sample key of RFC 6455', () => {
  assert.equal(accept('dGhlIHNhbXBsZSBub25jZQ=='), 's3pPLMBiTxaQ9kYGzzhZRbK+xOo=')
})
