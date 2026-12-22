// The page's own requests, without a browser. Run: node --test tools/portal
import assert from 'node:assert/strict'
import { afterEach, test } from 'node:test'
import { list } from '../../components/portal/web/api.js'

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
