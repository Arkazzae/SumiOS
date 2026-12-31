// The windows of a workspace share it as tiles. They sit in a tree: a node is either a split,
// { row, k, a, b }, whose part k goes to a, or a place, { tabs, top }, with one or more windows.
// Only the shape is kept here. What a window is, and whether it takes part, the desktop knows.
export const GAP = 8
const LEAST = { wide: 440, high: 240 } // A new window splits no place into less than this.

export const placeOf = (tree, w) => !tree ? null : tree.tabs ? tree.tabs.includes(w) ? tree : null
  : placeOf(tree.a, w) ?? placeOf(tree.b, w)
export const placesOf = tree => !tree ? [] : tree.tabs ? [tree] : [...placesOf(tree.a), ...placesOf(tree.b)]

const here = (n, up) => placesOf(n).some(place => place.tabs.some(up))
const within = (v, least, most) => Math.max(least, Math.min(most, v))

// Gives each place with a window that is up its rectangle, and each split its gap. A place whose
// windows are all in the dock leaves its room to the neighbour and gets it back later.
export function layout(tree, r, up, put, cut) {
  if (!tree || !here(tree, up)) return
  if (tree.tabs) return put(tree, r)
  const a = here(tree.a, up), b = here(tree.b, up)
  if (!a || !b) return layout(a ? tree.a : tree.b, r, up, put, cut)
  const length = (tree.row ? r.w : r.h) - GAP
  const least = Math.min(tree.row ? 300 : 150, length / 2)
  const first = Math.round(within(length * tree.k, least, length - least))
  cut?.(tree, r, first, length)
  layout(tree.a, tree.row ? { ...r, w: first } : { ...r, h: first }, up, put, cut)
  layout(tree.b, tree.row ? { ...r, x: r.x + first + GAP, w: length - first }
    : { ...r, y: r.y + first + GAP, h: length - first }, up, put, cut)
}

export function places(tree, r, up) {
  const found = new Map()
  layout(tree, r, up, (place, box) => found.set(place, box))
  return found
}

function replace(tree, old, now) {
  if (tree === old) return now
  if (!tree || tree.tabs) return tree
  tree.a = replace(tree.a, old, now)
  tree.b = replace(tree.b, old, now)
  return tree.a ? tree.b ? tree : tree.a : tree.b
}

// Each of these returns the tree as it is afterwards.
export function take(tree, w) {
  const place = placeOf(tree, w)
  if (!place) return tree
  place.tabs.splice(place.tabs.indexOf(w), 1)
  if (place.top === w) place.top = place.tabs.at(-1)
  return place.tabs.length ? tree : replace(tree, place, null)
}

// Puts a window on the given side of a place or of a whole tree, or into the place as a tab.
export function join(tree, w, near, side) {
  if (!tree) return { tabs: [w], top: w }
  if (side === 'middle') {
    near.tabs.splice(near.tabs.indexOf(near.top) + 1, 0, w)
    near.top = w
    return tree
  }
  const own = { tabs: [w], top: w }, before = side === 'left' || side === 'top'
  return replace(tree, near, { row: side === 'left' || side === 'right', k: .5,
    a: before ? own : near, b: before ? near : own })
}

// Where a new window goes: beside the active one, or beside the largest that still has room. When
// all the tiles would become too small it is a tab of the active one.
export function settle(tree, w, r, up, active) {
  if (!tree || !here(tree, up)) return join(tree, w, tree, 'right')
  const found = places(tree, r, up), area = ([, box]) => box.w * box.h
  const order = [...found].sort((a, b) => area(b) - area(a)).sort(([a], [b]) => (b === active) - (a === active))
  for (const [place, box] of order) {
    const wide = (box.w - GAP) / 2 >= LEAST.wide, high = (box.h - GAP) / 2 >= LEAST.high
    if (wide && (box.w > box.h * 1.1 || !high)) return join(tree, w, place, 'right')
    if (high) return join(tree, w, place, 'bottom')
  }
  return join(tree, w, order[0][0], 'middle')
}

export function swap(tree, w, other) {
  const a = placeOf(tree, w), b = placeOf(tree, other)
  if (!a || !b || a === b) return
  a.tabs[a.tabs.indexOf(w)] = a.top = other
  b.tabs[b.tabs.indexOf(other)] = b.top = w
}

export function half(r, side) {
  const w = (r.w - GAP) / 2, h = (r.h - GAP) / 2
  return side === 'left' ? { ...r, w } : side === 'right' ? { ...r, x: r.x + w + GAP, w }
    : side === 'top' ? { ...r, h } : side === 'bottom' ? { ...r, y: r.y + h + GAP, h } : r
}

// Where a dragged window would land. The edge of the workspace puts it beside all the others.
export function goalAt(tree, w, r, up, x, y) {
  const found = places(tree, r, up)
  const edge = x < r.x + 10 ? 'left' : x > r.x + r.w - 10 ? 'right' : y < r.y + 6 ? 'top' : ''
  if (edge && found.size > 1) return { near: tree, side: edge, box: half(r, edge) }
  for (const [place, box] of found) {
    if (x < box.x - GAP || x > box.x + box.w + GAP || y < box.y - GAP || y > box.y + box.h + GAP) continue
    if (place.tabs.length === 1 && place.top === w) return null
    const fx = (x - box.x) / box.w, fy = (y - box.y) / box.h
    const dx = Math.min(fx, 1 - fx), dy = Math.min(fy, 1 - fy)
    const side = dx > .3 && dy > .26 ? 'middle'
      : dx * box.w < dy * box.h ? fx < .5 ? 'left' : 'right' : fy < .5 ? 'top' : 'bottom'
    return { near: place, side, box: half(box, side) }
  }
  return null
}
