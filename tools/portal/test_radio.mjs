// The station list must keep every byte it does not understand and count as apps/radio/list.c does.
import assert from 'node:assert/strict'
import { readFileSync } from 'node:fs'
import { test } from 'node:test'
import * as radio from '../../components/portal/web/radio-list.js'

const BOM = '\xef\xbb\xbf'
const utf8 = s => radio.toText(new TextEncoder().encode(s))
const names = list => radio.stations(list).map(s => radio.shown(radio.title(s)))
const edit = (text, at, what) => {
  const list = radio.parse(text)
  return radio.write(radio.change(list, radio.stations(list)[at].id, what))
}
// Lines of another program, Windows ends, Latin-1 bytes and no end of the last line.
const FOREIGN = [BOM + '#EXTM3U url-tvg="x"', '#PLAYLIST: Mine', '#EXTINF:-1 tvg-logo="a,b" group-title="PL",First',
  '#EXTVLCOPT:network-caching=1000', 'http://one.example/a', '', '# note', 'local file.mp3',
  '#EXTINF:0,Caf\xe9', 'https://two.example/b', '#EXTGRP:x', 'http://three.example:80/c'].join('\r\n')

test('a list nobody edits comes back byte for byte', () => {
  const mine = readFileSync(new URL('../../apps/radio/stations.m3u', import.meta.url))
  for (const text of [FOREIGN, radio.toText(mine), '', '\n', '\r\n\r\n', BOM, BOM + BOM + 'http://a.b', '#EXTINF:-1,No address'])
    assert.equal(radio.write(radio.parse(text)), text)
  const all = Uint8Array.from({ length: 256 }, (_, i) => i)
  assert.deepEqual(radio.toBytes(radio.write(radio.parse(radio.toText(all)))), all)
})

test('the names and addresses are those the app reads', () => {
  const list = radio.parse(FOREIGN)
  assert.deepEqual(radio.stations(list).map(s => [s.name, s.source]),
    [['First', 'http://one.example/a'], ['Caf\xe9', 'https://two.example/b'], ['', 'http://three.example:80/c']])
  assert.equal(names(list)[2], 'three.example')
  for (const s of radio.stations(list)) assert.equal(radio.problem(s), '')
})

test('an edit changes only its own text', () => {
  assert.equal(edit(FOREIGN, 0, { name: 'Złote, "x" $&' }), FOREIGN.replace(',First', () => utf8(',Złote, "x" $&')))
  assert.equal(edit(FOREIGN, 1, { source: ' HTTPS://two.example/New ' }), FOREIGN.replace('two.example/b', 'two.example/New'))
  assert.equal(edit(FOREIGN, 2, { name: 'Third' }), FOREIGN.replace('http://three', '#EXTINF:-1,Third\r\nhttp://three'))
  assert.equal(edit(FOREIGN, 0, { name: 'First', source: 'http://one.example/a' }), FOREIGN)
  assert.equal(edit('#EXTINF:-1\nhttp://a.b\n', 0, { name: 'A' }), '#EXTINF:-1,A\nhttp://a.b\n')
  assert.equal(edit('#EXTINF:-1 x="1\nhttp://a.b\n', 0, { name: 'A' }), '#EXTINF:-1 x="1",A\nhttp://a.b\n')
})

test('moving and removing leave the other lines in place', () => {
  const list = radio.parse(FOREIGN), [a, b, c] = radio.stations(list), sorted = t => t.replace(BOM, '').split('\r\n').filter(Boolean).sort()
  const moved = radio.write(radio.move(list, c.id, 0))
  assert.deepEqual(names(radio.parse(moved)).slice(0, 2), ['three.example', 'First'])
  // The last line had no end and gets one, as another follows it now.
  assert.deepEqual(sorted(moved), sorted(FOREIGN))
  assert.equal(radio.write(radio.move(radio.move(list, a.id, 1), a.id, 0)), FOREIGN)
  assert.equal(radio.move(list, a.id, 3), list)
  assert.equal(radio.write(radio.remove(list, b.id)), FOREIGN.replace('#EXTINF:0,Caf\xe9\r\nhttps://two.example/b\r\n', ''))
  const marked = radio.parse(BOM + 'http://a.b\n' + BOM + 'http://c.d\n')
  assert.equal(radio.write(radio.move(marked, radio.stations(marked)[1].id, 0)), BOM + 'http://c.d\nhttp://a.b\n')
})

test('a new station follows the last one', () => {
  for (const text of ['', FOREIGN, 'http://a.b\n#EXTINF:-1,Later']) {
    const [more, id] = radio.add(radio.parse(text)), made = radio.stations(more).at(-1)
    assert.equal(made.id, id)
    assert.equal(radio.problem(made), 'radioBad')
    const full = radio.write(radio.change(more, id, { name: 'New', source: 'http://new.example/' }))
    assert.equal(names(radio.parse(full)).at(-1), 'New')
    assert.equal(radio.write(radio.remove(radio.parse(full), 0)), full)
  }
  assert.equal(radio.write(radio.add(radio.parse(''))[0]).split('\n')[0], '#EXTM3U')
})

test('what the app would skip is refused before saving', () => {
  const problem = what => {
    const list = radio.parse('#EXTINF:-1,A\nhttp://a.b\n'), id = radio.stations(list)[0].id, next = radio.stations(radio.change(list, id, what))[0]
    for (const key in what) assert.equal(radio.shown(next[key]), what[key], 'typing stays in the field')
    return radio.problem(next)
  }
  for (const source of ['', 'ftp://a.b', 'http://', 'http:///a', 'a.b', 'http://a.b/c d']) assert.equal(problem({ source }), 'radioBad', source)
  assert.equal(problem({ source: 'http://' + 'a'.repeat(504) }), '')
  assert.equal(problem({ source: 'http://' + 'a'.repeat(505) }), 'radioLong')
  assert.equal(problem({ source: 'http://' + 'a'.repeat(700) }), 'radioLong')
  assert.equal(problem({ name: 'n'.repeat(628) }), '')
  assert.equal(problem({ name: 'n'.repeat(640) }), 'radioLong')
  assert.equal(problem({ name: '' }), '')
})

test('the limits of the app are counted', () => {
  const many = (n, name) => radio.parse(Array.from({ length: n }, (_, i) => `#EXTINF:-1,${name}\nhttp://h/${String(i).padStart(3, '0')}\n`).join(''))
  assert.equal(radio.fits(many(40, 'A')), radio.MOST)
  assert.equal(radio.fits(many(32, 'n'.repeat(200))), 32)
  const long = radio.parse(`http://h/${'a'.repeat(490)}\n`.repeat(20))
  assert.equal(radio.fits(long), 8)
  assert.equal(radio.fits(radio.parse('# x\n'.repeat(17000) + 'http://a.b\n')), 0)
  assert.equal(radio.title({ name: utf8('ł'.repeat(60)) }).length, 94)
})
