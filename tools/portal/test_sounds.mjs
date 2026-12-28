// What the windows with sound tell about a file from its first bytes and its folder.
import assert from 'node:assert/strict'
import { test } from 'node:test'
import { album, albums, isSong, songs, tagsOf } from '../../components/portal/web/audio-tags.js'
import { byDay, recordings } from '../../components/portal/web/recordings.js'
import { id3, mp3, wav } from './sample-sounds.mjs'

// Reads as the window does: only as much of the file as the last answer asked for.
function look(file) {
  let n = 1, found = tagsOf(file.subarray(0, n), file.length)
  while (n < found.need) found = tagsOf(file.subarray(0, n = found.need), file.length)
  return { ...found, read: n }
}

test('the tags of each version give a title and an artist', () => {
  for (const version of [2, 3, 4]) {
    const name = version === 2 ? 'Café' : 'Żółta łódź Ёлка', found = look(mp3(61, 1, id3(version, name, 'Nora Vale')))
    assert.deepEqual([found.title, found.artist, found.seconds], [name, 'Nora Vale', 61], 'version ' + version)
    assert(found.read < 7000)
  }
  assert.deepEqual(look(mp3(48)), { title: '', artist: '', need: 6144, seconds: 48, read: 6144 })
})

test('a picture before the title is passed over', () => {
  const picture = Buffer.concat([Buffer.from('APIC'), Buffer.from([0, 1, 0x86, 0xa0, 0, 0]), Buffer.alloc(100000, 255)])
  const file = mp3(30, 1, id3(3, 'After', 'Someone', picture)), found = look(file)
  assert.deepEqual([found.title, found.seconds], ['After', 30])
  assert(found.read < 110000)
  assert.deepEqual([tagsOf(file.subarray(0, 50000), file.length).title, tagsOf(file.subarray(0, 50000), file.length).seconds], ['', 0])
})

test('tags with hidden bytes and big-endian text are read', () => {
  const text = Buffer.from([1, 254, 255, 0, 65, 1, 0x7b]) // "AŻ", with the high byte first.
  const body = Buffer.concat([Buffer.from('TIT2'), Buffer.from([0, 0, 0, text.length, 0, 0]), text])
  const hidden = Buffer.from([...body].flatMap((b, i) => b === 255 && (body[i + 1] >= 224 || !body[i + 1]) ? [255, 0] : [b]))
  const tag = Buffer.concat([Buffer.from([73, 68, 51, 3, 0, 128, 0, 0, 0, hidden.length]), hidden])
  assert.equal(tagsOf(tag, 1000).title, 'AŻ')
})

test('a table of the whole file tells the length, and noise tells nothing', () => {
  const file = Buffer.from(mp3(10)), first = Buffer.from(file.subarray(0, 24))
  // A larger first frame with the table that encoders write, for 2500 frames of 24 ms.
  const head = Buffer.alloc(24 * 8)
  first.copy(head, 0, 0, 4)
  head[2] = 0x84
  head.write('Xing', 13)
  head.writeUInt32BE(1, 17)
  head.writeUInt32BE(2500, 21)
  assert.equal(look(Buffer.concat([head, file])).seconds, 60)
  assert.equal(look(Buffer.alloc(9000, 1)).seconds, 0)
  assert.equal(look(Buffer.from('ID3')).title, '')
  for (let i = 0; i < 300; i++) {
    const broken = Buffer.from(mp3(1, 1, id3(2 + i % 3, 'Title', 'Artist')))
    for (let k = 0; k < 12; k++) broken[Math.random() * 90 | 0] = Math.random() * 256
    const { seconds, title } = tagsOf(broken, broken.length)
    assert(Number.isFinite(seconds) && typeof title === 'string')
  }
})

const file = (name, size = 1000) => ({ name, size, time: 0, dir: false }), dir = name => ({ name, size: 0, time: 0, dir: true })

test('folders are albums, as the Music app lists them', () => {
  assert.deepEqual(['a.mp3', 'B.MP3', '.a.mp3', 'a.mp4', '.mp3', 'a.mp3.txt'].map(isSong), [true, true, false, false, false, false])
  const all = albums([dir('Nora Vale - Low Tide'), dir('.hidden'), dir('Demos'), file('x.mp3'), dir('A - B - C')])
  assert.deepEqual(all.map(a => [a.artist, a.title, a.path]), [['Nora Vale', 'Low Tide', '/music/Nora Vale - Low Tide'],
    ['', 'Demos', '/music/Demos'], ['A', 'B - C', '/music/A - B - C'], ['', '', '/music']])
  const many = albums([...Array.from({ length: 30 }, (_, i) => dir('a' + i)), dir('ż'.repeat(66)), file('x.mp3')])
  assert.deepEqual([many.length, many.filter(a => a.fits).length, many.at(-1).fits], [32, 28, true])
})

test('the limits of an album are those of the app', () => {
  const list = Array.from({ length: 40 }, (_, i) => file(i + '.mp3')), a = album('A - B')
  assert.equal(songs(list, a).filter(s => s.fits).length, 32)
  assert.deepEqual(songs([file('cover.565'), file('01 One.mp3')], a), [{ file: '01 One.mp3', path: '/music/A - B/01 One.mp3', name: '01 One', size: 1000, time: 0, fits: true }])
  // Long names leave room for fewer, and a short one after them still goes in.
  const long = songs([...Array.from({ length: 12 }, (_, i) => file('n'.repeat(200) + i + '.mp3')), file('s.mp3')], a)
  assert.equal(long.filter(s => s.fits).length, 10)
  assert(long.at(-1).fits)
})

test('recordings are those the Recorder app lists, by its numbers', () => {
  const list = recordings([file('S0002.wav', wav(2.5).length), file('S0010.WAV', 44), dir('S0003.wav'), file('S0004.tmp'), file('s0005.wav'),
    file('S0006.wav', 43), file('S00070.wav'), file('note.wav'), file('S0011.wav', 44 + 22050 * 75)])
  assert.deepEqual(list.map(r => [r.number, r.seconds, r.path]), [[11, 75, '/recordings/S0011.wav'], [10, 0, '/recordings/S0010.WAV'], [2, 2, '/recordings/S0002.wav']])
  assert.deepEqual(recordings([]), [])
})

test('a day is a heading, and a time without a clock is not a day', () => {
  const day = 20800 * 86400, times = [day + 86400, day + 86399, day, 315532800, 0]
  assert.deepEqual(byDay(times.map(time => ({ time }))).map(d => [d.day, d.list.length]), [[20801, 1], [20800, 2], [null, 2]])
})
