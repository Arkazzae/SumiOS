// The page's own requests, without a browser. Run: node --test tools/portal
import assert from 'node:assert/strict'
import { afterEach, test } from 'node:test'
import { readdirSync, readFileSync } from 'node:fs'
import { bytes, get, list, text } from '../../components/portal/web/api.js'

const own = globalThis.fetch
afterEach(() => { globalThis.fetch = own })

// Answers the pages of a folder one after another, and keeps what was asked.
function serve(pages) {
  const asked = []
  globalThis.fetch = async url => {
    asked.push(url)
    const page = pages[asked.length - 1]
    return new Response(JSON.stringify(page), { status: page.error ? 503 : 200 })
  }
  return asked
}
const file = name => ({ name, dir: false, size: 1, time: 0 })

test('a folder in one piece needs one request', async () => {
  const asked = serve([{ path: '/a b', entries: [file('x')], free: 5, total: 9 }])
  assert.deepEqual(await list('/a b'), { path: '/a b', entries: [file('x')], free: 5, total: 9 })
  assert.deepEqual(asked, ['/api/files?path=%2Fa%20b'])
})

test('a long folder comes in pieces, with the free space of the last one', async () => {
  const asked = serve([
    { path: '/n', entries: [file('a'), file('b')], next: 7, free: 0, total: 0 },
    { path: '/n', entries: [], next: 9, free: 0, total: 0 },
    { path: '/n', entries: [file('c')], free: 5, total: 9 }])
  assert.deepEqual(await list('/n'), { path: '/n', entries: ['a', 'b', 'c'].map(file), free: 5, total: 9 })
  assert.deepEqual(asked.slice(1), ['/api/files?path=%2Fn&after=7', '/api/files?path=%2Fn&after=9'])
})

test('a piece that fails fails the folder, and one that goes back ends it', async () => {
  serve([{ path: '/', entries: [file('a')], next: 3 }, { error: 'card' }])
  await assert.rejects(list('/'), { word: 'card' })
  const asked = serve([{ path: '/', entries: [], next: 3 }, { path: '/', entries: [], next: 3 }])
  await list('/')
  assert.equal(asked.length, 2)
})

test('what a timer asks for is marked, with everything that follows from it', async () => {
  const pages = () => [{ path: '/n', entries: [], next: 7 }, { path: '/n', entries: [] }, {}, {}, {}]
  const all = async timer => {
    const asked = serve(pages())
    await list('/n', timer)
    await get('/api/status', timer)
    await text('/a', timer)
    await bytes('/a', timer)
    return asked
  }
  const plain = await all()
  assert.ok(plain.length === 5 && plain.every(url => !url.includes('auto')))
  assert.deepEqual(await all(true), plain.map(url => url + (url.includes('?') ? '&' : '?') + 'auto=1'))
})

test('every setInterval marks its requests, or is known to make none', () => {
  const web = new URL('../../components/portal/web/', import.meta.url)
  const quiet = ['pair.js: show', 'widgets.js: renderClock', 'win-calendar.js: () => { if (!busy']
  const marks = ['device.js: () => refresh(true)', "widgets.js: () => refresh('', true)", "win-settings.js: () => sync('poll')",
    'win-sushi.js: due, EVERY']
  const found = readdirSync(web).filter(name => name.endsWith('.js')).flatMap(name =>
    [...readFileSync(new URL(name, web), 'utf8').matchAll(/setInterval\((?=([^\n]*))/g)].map(m => `${name}: ${m[1]}`))
  assert.deepEqual(found.filter(line => ![...quiet, ...marks].some(known => line.startsWith(known))), [])
  assert.equal(found.length, quiet.length + marks.length)
})
