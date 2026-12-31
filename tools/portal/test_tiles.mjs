// Where the windows of the desktop go: the tree of tiles, and what a dragged window would do to it.
import assert from 'node:assert/strict'
import { test } from 'node:test'
import { GAP, goalAt, join, layout, placeOf, places, placesOf, settle, swap, take } from '../../components/portal/web/tiles.js'

const space = { x: 8, y: 8, w: 1424, h: 780 }, up = w => !w.min
const windows = names => [...names].map(name => ({ name }))
const boxes = (tree, r = space) => Object.fromEntries([...places(tree, r, up)].map(([place, box]) => [place.top.name, box]))
// Opens one window after another, each while the one before is active.
const opened = (list, r = space) => list.reduce((tree, w, i) => settle(tree, w, r, up, i ? placeOf(tree, list[i - 1]) : null), null)

test('the first window has everything, the second half of it, the third a quarter', () => {
  const [a, b, c] = windows('abc')
  assert.deepEqual(boxes(opened([a])), { a: space })
  assert.deepEqual(boxes(opened([a, b])), { a: { ...space, w: 708 }, b: { ...space, x: 724, w: 708 } })
  const three = boxes(opened([a, b, c]))
  assert.deepEqual(three.a, { ...space, w: 708 })
  assert.deepEqual(three.b, { x: 724, y: 8, w: 708, h: 386 })
  assert.deepEqual(three.c, { x: 724, y: 402, w: 708, h: 386 })
})

test('the tiles never overlap and leave one gap between them', () => {
  const tree = opened(windows('abcdefgh')), all = [...places(tree, space, up).values()]
  for (const [i, a] of all.entries()) for (const b of all.slice(i + 1)) {
    const apart = Math.max(b.x - a.x - a.w, a.x - b.x - b.w, b.y - a.y - a.h, a.y - b.y - b.h)
    assert(apart >= GAP, JSON.stringify([a, b]))
  }
  for (const r of all) assert(r.x >= 8 && r.y >= 8 && r.x + r.w <= 1432 && r.y + r.h <= 788)
})

test('without room for one more tile a window becomes a tab of the active one', () => {
  const [a, b] = windows('ab'), tree = opened([a, b], { x: 8, y: 8, w: 760, h: 400 })
  assert.equal(placesOf(tree).length, 1)
  assert.deepEqual(tree.tabs, [a, b])
  assert.equal(tree.top, b)
})

test('a window in the dock leaves its room to the neighbour and gets it back', () => {
  const [a, b, c] = windows('abc'), tree = opened([a, b, c]), before = boxes(tree)
  b.min = true
  assert.deepEqual(boxes(tree), { a: before.a, c: { ...space, x: 724, w: 708 } })
  b.min = false
  assert.deepEqual(boxes(tree), before)
})

test('closing gives the room back, down to an empty workspace', () => {
  const [a, b, c] = windows('abc')
  let tree = take(opened([a, b, c]), a)
  assert.deepEqual(boxes(tree), { b: { ...space, h: 386 }, c: { ...space, y: 402, h: 386 } })
  tree = take(tree, b)
  assert.deepEqual(boxes(tree), { c: space })
  assert.equal(take(tree, c), null)
  assert.equal(take(tree, a), tree) // One that is not there changes nothing.
})

test('a closed tab shows the one before it', () => {
  const [a, b, c] = windows('abc')
  let tree = join(null, a, null, 'left')
  tree = join(tree, b, tree, 'middle')
  tree = join(tree, c, tree, 'middle')
  assert.deepEqual(tree.tabs, [a, b, c])
  tree = take(tree, c)
  assert.equal(tree.top, b)
  assert.equal(take(tree, a).top, b)
})

test('two windows change places, and the shape stays', () => {
  const [a, b, c] = windows('abc'), tree = opened([a, b, c]), before = boxes(tree)
  swap(tree, a, c)
  assert.deepEqual(boxes(tree), { c: before.a, b: before.b, a: before.c })
})

test('a border keeps the least size of both sides', () => {
  const tree = opened(windows('ab'))
  for (const k of [.01, .99]) {
    tree.k = k
    const { a, b } = boxes(tree)
    assert.equal(Math.min(a.w, b.w), 300)
    assert.equal(a.w + b.w + GAP, space.w)
  }
})

test('each split tells where its border is', () => {
  const cuts = []
  layout(opened(windows('abc')), space, up, () => {}, (node, r, first, length) => cuts.push([node.row, r.x, first, length]))
  assert.deepEqual(cuts, [[true, 8, 708, 1416], [false, 724, 386, 772]])
})

test('a dragged window lands beside another, on it as a tab, or beside all of them', () => {
  const [a, b, c] = windows('abc'), tree = opened([a, b, c]), at = (x, y) => goalAt(tree, c, space, up, x, y)
  assert.deepEqual([at(362, 398).side, at(362, 398).near], ['middle', placeOf(tree, a)])
  assert.equal(at(60, 398).side, 'left')
  assert.equal(at(362, 60).side, 'top')
  assert.equal(at(362, 740).side, 'bottom')
  assert.deepEqual(at(10, 398), { near: tree, side: 'left', box: { ...space, w: 708 } })
  assert.equal(at(1100, 600), null) // Its own place.
  assert.equal(at(-200, 398).side, 'left') // Past the edge is the edge.
})
