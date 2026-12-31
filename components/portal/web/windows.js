// The windows of the desktop: which are open, where they are and how the person moves them. A
// workspace shows its windows as tiles that fill it, whose shape tiles.js keeps, or lets them lie
// freely. On a phone the active one has the whole screen.
import { desktopMotion } from './desktop-motion.js'
import { h, icon, PATHS } from './dom.js'
import { iconOf } from './extensions.js'
import { t } from './i18n.js'
import { look, setLook, wallpaper } from './look.js'
import { hint } from './shortcuts.js'
import { GAP, goalAt, half, join, layout, placeOf, places, placesOf, settle, swap, take } from './tiles.js'

const DOCK = 80 // The room the dock needs below the windows.
const PLUS = 'M8 3.2v9.6M3.2 8h9.6'

export function makeWindows({ apps, dock, dockButton, menu, tell, changed, rest }) {
  const wide = matchMedia('(min-width: 761px)')
  const area = h('div', { class: 'area' })
  const strip = h('nav', { class: 'strip', 'aria-label': t('rooms'), hidden: true })
  const preview = h('div', { class: 'snap-preview', hidden: true, 'aria-hidden': 'true' })
  area.append(preview)
  const motion = desktopMotion(dock)
  const listeners = new AbortController()
  const wins = {}
  let top = 10, room = { tree: null, bare: false }, rooms = [room], over = false, shown = true

  const all = () => Object.values(wins)
  const tiled = w => look.tiles && wide.matches && !w?.float
  const up = w => !w.min && !w.held
  const placed = w => tiled(w) ? placeOf(w.room.tree, w) : null
  const covered = w => { const place = placed(w); return !!place && place.top !== w }
  const seen = () => all().filter(w => w.room === room && !w.min && !room.bare && !covered(w))
  const highest = list => list.reduce((best, w) => !best || w.z > best.z ? w : best, null)
  const active = () => shown ? highest(seen()) : null

  // --- Where the windows are ---

  const space = () => ({ x: GAP, y: GAP, w: area.clientWidth - 2 * GAP,
    h: area.clientHeight - GAP - (look.hideDock ? GAP : DOCK) })
  const whole = () => ({ x: 0, y: 0, w: area.clientWidth, h: area.clientHeight - (look.hideDock ? 0 : DOCK) })
  function slotBox(slot) {
    if (slot === 'max') return whole()
    const side = half(space(), slot.replace(/^(top|bottom)-/, ''))
    return slot.includes('-') ? half(side, slot.split('-')[0]) : side
  }
  const canTile = w => wide.matches && area.clientWidth >= w.app.minW * 2 + 3 * GAP

  // An empty workspace goes, and a free one always waits at the end.
  function tidy() {
    const used = q => all().some(w => w.room === q)
    rooms = rooms.filter(q => q === room || used(q))
    if (used(rooms.at(-1))) rooms.push({ tree: null, bare: false })
    // A window opened on a phone or with the tiles off gets its place when there are tiles.
    for (const w of all()) if (tiled(w) && !placeOf(w.room.tree, w)) {
      const beside = highest(all().filter(o => o !== w && o.room === w.room && !o.min && placeOf(o.room.tree, o)))
      w.room.tree = settle(w.room.tree, w, space(), up, beside && placeOf(w.room.tree, beside))
      w.slot = ''
    }
    for (const q of rooms) for (const place of placesOf(q.tree))
      if (!up(place.top)) place.top = place.tabs.find(up) ?? place.top
  }

  function render(why) {
    tidy()
    const boxes = new Map(), cuts = new Set(), at = rooms.indexOf(room), a = active()
    if (tiled()) for (const q of rooms) {
      const cut = q === room && !over && !q.bare && shown ? (node, r, first, length) => {
        cuts.add(cutOf(node).el)
        placeCut(node, r, first, length)
      } : null
      layout(q.tree, space(), up, (place, r) => { for (const w of place.tabs) boxes.set(w, r) }, cut)
    }
    for (const el of area.querySelectorAll('.cut')) if (!cuts.has(el)) el.remove()
    for (const el of cuts) if (!el.isConnected) area.append(el)
    for (const w of all()) {
      const { el } = w, place = placed(w), under = !w.drag && (covered(w) || !wide.matches && w !== a)
      const box = w.now = w.drag ?? (w.slot === 'max' ? whole() : boxes.get(w) ?? (w.slot ? slotBox(w.slot) : { x: w.x, y: w.y, w: w.w, h: w.h }))
      Object.assign(el.style, { left: box.x + 'px', top: box.y + 'px', width: box.w + 'px', height: box.h + 'px', transform: '',
        translate: `${(rooms.indexOf(w.room) - at) * (area.clientWidth + 40)}px`,
        zIndex: w.z + (w.drag ? 3e6 : w.slot === 'max' ? 2e6 : tiled(w) ? 0 : 1e6) })
      el.dataset.slot = w.slot
      el.classList.toggle('active', w === a)
      el.classList.toggle('tile', boxes.has(w) && w.slot !== 'max' && !w.drag)
      el.classList.toggle('away', w.room !== room)
      const visible = shown && !w.min && !under && !w.room.bare
      // A tab changes places with another at once, and a phone shows one window after another.
      motion.show(w, visible, dockButton(w.app.id), under || w.under ? 'page' : why)
      w.under = under
      el.inert = !visible || w.room !== room || over
      drawMax(w)
      drawTabs(w, place && !under && !w.drag ? place.tabs.filter(up) : [])
      w.inst?.active?.(w === a && !over, visible && w.room === room)
    }
    area.classList.toggle('over', over)
    strip.hidden = !over
    if (over) { spread(); drawStrip() }
    changed(a)
  }

  function drawMax(w) {
    const max = w.slot === 'max' || !!w.slot
    if (w.drawn === max) return
    w.drawn = max
    w.maxButton.replaceChildren(icon(max ? PATHS.restore : PATHS.maximize, { size: 12, box: 14, stroke: 1.5 }))
    w.maxButton.setAttribute('aria-label', t(max ? 'restoreA' : 'maximizeA', { name: t(w.app.id) }))
    hint(w.maxButton, 'keyMax', 'desk', t(max ? 'restore' : 'maximize'))
  }

  // Windows in one place show as tabs. The tabs are drawn only when they change: a press raises
  // the window first, and must not take away the button it is on.
  function drawTabs(w, list) {
    const key = list.length > 1 ? list.map(o => o.app.id).join() : ''
    if (w.tabbed === key) return
    w.tabbed = key
    w.tabs.hidden = !key
    w.el.classList.toggle('stacked', !!key)
    w.tabs.replaceChildren(...key ? list.map(o => {
      const name = t(o.app.id)
      return h('div', { class: 'tab' + (o === w ? ' on' : ''), onPointerdown: e => { if (!e.target.closest('.tab-x')) drag(e, o, true) } },
        h('button', { type: 'button', class: 'tab-name', role: 'tab', 'aria-selected': String(o === w),
          onClick: () => { raise(o); focus(o) } }, h('img', { src: iconOf(o.app.id), alt: '', width: 18, height: 18, draggable: 'false' }),
        h('span', { text: name })),
        h('button', { type: 'button', class: 'tab-x', 'aria-label': t('closeA', { name }), onClick: () => close(o.app.id) },
          icon(PATHS.close, { size: 10, box: 14, stroke: 1.6 })))
    }) : [])
  }

  // --- The space between two tiles ---

  // It moves the border. A double click makes both parts equal, and so do the arrows step by step.
  const share = (node, k) => { node.k = Math.max(.1, Math.min(.9, k)); render() }
  function cutOf(node) {
    if (node.cut) return node.cut
    const el = h('div', { class: 'cut', role: 'separator', tabindex: 0, 'aria-label': t('split'),
      onDblclick: () => share(node, .5), onKeydown: e => {
        const step = { ArrowLeft: -.03, ArrowUp: -.03, ArrowRight: .03, ArrowDown: .03 }[e.key]
        if (!step || e.altKey || e.ctrlKey || e.metaKey) return
        e.preventDefault()
        share(node, node.k + step)
      }, onPointerdown: e => {
        if (e.button) return
        e.preventDefault()
        const { r, at, length } = node.cut, before = node.k, box = area.getBoundingClientRect()
        const place = m => node.row ? m.clientX - box.left : m.clientY - box.top
        const off = place(e) - at
        area.classList.add('still')
        el.classList.add('on')
        track(e, m => share(node, (place(m) - off - (node.row ? r.x : r.y)) / length), ok => {
          area.classList.remove('still')
          el.classList.remove('on')
          if (!ok) share(node, before)
        })
      } })
    return node.cut = { el }
  }
  function placeCut(node, r, first, length) {
    const { el } = node.cut, at = (node.row ? r.x : r.y) + first
    Object.assign(node.cut, { r, at, length })
    el.classList.toggle('row', node.row)
    el.setAttribute('aria-orientation', node.row ? 'vertical' : 'horizontal')
    el.setAttribute('aria-valuenow', Math.round(first / length * 100))
    Object.assign(el.style, node.row
      ? { left: at - 2 + 'px', top: r.y + 'px', width: GAP + 4 + 'px', height: r.h + 'px' }
      : { left: r.x + 'px', top: at - 2 + 'px', width: r.w + 'px', height: GAP + 4 + 'px' })
  }

  // --- What the person does with a window ---

  function raise(w) {
    const place = placed(w)
    const same = w.z === top && !w.min && w.room === room && !room.bare && (!place || place.top === w)
    if (same) return
    room = w.room
    room.bare = false
    w.min = false
    if (place) place.top = w
    if (tiled(w)) for (const o of all()) if (o !== w && o.room === room && tiled(o)) o.slot = ''
    w.z = ++top
    render()
  }

  function focus(w = active()) {
    if (!w) return rest()
    if (w.el.contains(document.activeElement)) return
    const last = w.last?.isConnected && w.last.getClientRects().length ? w.last : null
    ;(last || w.el).focus({ preventScroll: true })
  }

  function minimize(w) {
    w.min = true
    if (w.slot === 'max' && tiled(w)) w.slot = ''
    render()
    if (active()) focus()
    else dockButton(w.app.id).focus({ preventScroll: true })
  }

  function align(w, slot) {
    raise(w)
    w.slot = slot
    render()
    focus(w)
  }
  const maximize = w => align(w, w.slot ? '' : 'max')
  // Half of the screen, and among tiles the edge of all of them.
  function toSide(w, side) {
    if (!tiled(w)) return align(w, side)
    w.slot = ''
    w.room.tree = take(w.room.tree, w)
    w.room.tree = join(w.room.tree, w, w.room.tree, side)
    raise(w)
    render()
    focus(w)
  }

  function setFloat(w, on) {
    w.slot = ''
    if (on) {
      const r = w.now
      w.room.tree = take(w.room.tree, w)
      Object.assign(w, { w: Math.min(w.app.w, r.w), h: Math.min(w.app.h, r.h) })
      Object.assign(w, { x: r.x + (r.w - w.w) / 2, y: r.y + (r.h - w.h) / 2 })
    }
    w.float = on
    raise(w)
    render()
  }
  function setTiles(on) {
    for (const w of all()) w.slot = ''
    setLook({ tiles: on })
  }

  function moveTo(w, q, follow = true) {
    if (!q || q === w.room) return
    w.room.tree = take(w.room.tree, w)
    w.room = q
    w.slot = ''
    if (follow) raise(w)
    render()
    tell(t('roomMoved', { name: t(w.app.id), n: rooms.indexOf(w.room) + 1 }))
  }
  function goRoom(q) {
    if (!q || q === room) return
    room = q
    render()
    if (!over) focus()
  }

  // The nearest window in a direction, straight ahead before to the side.
  function beside(dir, a = active()) {
    if (!a) return null
    const middle = r => [r.x + r.w / 2, r.y + r.h / 2], [ax, ay] = middle(a.now)
    const [dx, dy] = { left: [-1, 0], right: [1, 0], up: [0, -1], down: [0, 1] }[dir]
    return seen().filter(o => o !== a).map(o => {
      const [x, y] = middle(o.now), ahead = (x - ax) * dx + (y - ay) * dy
      return { o, ahead, far: ahead + 2 * (Math.abs((x - ax) * dy) + Math.abs((y - ay) * dx)) }
    }).filter(one => one.ahead > 20).sort((a, b) => a.far - b.far)[0]?.o
  }
  function go(dir) {
    const o = beside(dir)
    if (!o) return
    raise(o)
    focus(o)
  }
  function trade(dir) {
    const a = active(), o = beside(dir)
    if (!o || !placed(a) || !placed(o)) return
    swap(room.tree, a, o)
    render()
  }
  function toTabs(w) {
    const o = ['left', 'right', 'up', 'down'].map(dir => beside(dir, w)).find(o => o && placed(o))
    if (!o) return
    w.room.tree = take(w.room.tree, w)
    w.room.tree = join(w.room.tree, w, placeOf(w.room.tree, o), 'middle')
    raise(w)
    render()
  }

  function toggleDesktop() {
    over = false
    room.bare = !room.bare && seen().length > 0
    render('desktop')
    focus()
  }

  function cycle(step) {
    const open = all()
    if (!open.length) return
    const i = open.indexOf(active())
    const w = open[i < 0 ? 0 : (i + step + open.length) % open.length]
    raise(w)
    focus(w)
  }

  // The menu of a window: in the bar, on its title and in the dock.
  function arrangement(w) {
    const items = [{ text: t(w.slot ? 'restore' : 'maximize'), key: 'keyMax', run: () => maximize(w) }]
    if (!wide.matches) return []
    if (canTile(w)) for (const [slot, key] of [['left', 'keyLeftHalf'], ['right', 'keyRightHalf']])
      if (tiled(w) || w.slot !== slot) items.push({ text: t(key), key, run: () => toSide(w, slot) })
    if (look.tiles) items.push({ text: t(w.float ? 'unfloat' : 'float'), run: () => setFloat(w, !w.float) })
    if (placed(w) && seen().some(o => o !== w && placed(o))) items.push({ text: t('tabsJoin'), run: () => toTabs(w) })
    const at = rooms.indexOf(w.room)
    items.push(null)
    if (rooms[at + 1]) items.push({ text: t('moveRoomNext'), key: 'moveRoomNext', run: () => moveTo(w, rooms[at + 1]) })
    if (at) items.push({ text: t('moveRoomPrev'), key: 'moveRoomPrev', run: () => moveTo(w, rooms[at - 1]) })
    return items
  }

  // --- Dragging ---

  // Follows one pointer until it is let go. Esc, another window of the computer or a second finger
  // takes everything back.
  let stop = null
  function track(e, move, end) {
    stop?.()
    const own = new AbortController(), options = { signal: own.signal }
    const mine = m => m.pointerId === e.pointerId
    const finish = ok => {
      own.abort()
      stop = null
      area.classList.remove('tracking')
      end(ok)
    }
    stop = () => finish(false)
    area.classList.add('tracking')
    window.addEventListener('pointermove', m => { if (mine(m)) move(m) }, options)
    window.addEventListener('pointerup', m => { if (mine(m)) finish(true) }, options)
    window.addEventListener('pointercancel', m => { if (mine(m)) finish(false) }, options)
    window.addEventListener('blur', stop, options)
    window.addEventListener('keydown', key => {
      if (key.key !== 'Escape') return
      key.preventDefault()
      key.stopPropagation()
      finish(false)
    }, { capture: true, signal: own.signal })
  }

  const roomAt = m => {
    const el = document.elementFromPoint(m.clientX, m.clientY)?.closest('[data-room]')
    return el ? rooms[el.dataset.room] : null
  }
  function markRoom(q) {
    for (const el of document.querySelectorAll('[data-room]')) el.classList.toggle('drop', !!q && rooms[el.dataset.room] === q)
  }

  // Where a free window lands: a half or a corner at the sides, the whole space at the top.
  function edgeAt(w, x, y) {
    const width = area.clientWidth, height = area.clientHeight - DOCK
    if (y < 6) return { slot: 'max', box: whole() }
    const side = !canTile(w) ? '' : x < 12 ? 'left' : x > width - 12 ? 'right' : ''
    if (!side) return null
    const slot = (y < height * .2 ? 'top-' : y > height * .8 ? 'bottom-' : '') + side
    return { slot, box: slotBox(slot) }
  }

  function drag(e, w, tab = false) {
    if (e.button !== 0 || !e.isPrimary || !wide.matches || over) return
    if (!tab && e.target.closest('button, input, select, textarea, a, label, [role=menu]')) return
    const box = area.getBoundingClientRect(), sx = e.clientX - box.left, sy = e.clientY - box.top
    const tile = tiled(w), before = { slot: w.slot, z: w.z }
    let start = null, goal = null, to = null
    track(e, m => {
      const x = m.clientX - box.left, y = m.clientY - box.top
      if (!start) {
        if (Math.hypot(x - sx, y - sy) < 5) return
        // A tile or a half becomes a smaller window under the pointer, held where it was taken.
        const now = w.now, size = tile ? { w: Math.min(now.w, 460), h: Math.min(now.h, 300) }
          : w.slot ? { w: w.w, h: w.h } : { w: now.w, h: now.h }
        start = { ...size, x: tab ? sx - 70 : sx - (sx - now.x) * size.w / now.w, y: tab ? sy - 18 : now.y + Math.max(0, sy - now.y - 26) }
        w.held = tile && placed(w)?.tabs.filter(up).length > 1
        w.slot = ''
        w.z = ++top
        w.el.classList.add('moving')
      }
      w.drag = { w: start.w, h: start.h, x: start.x + x - sx, y: Math.max(0, Math.min(area.clientHeight - 40, start.y + y - sy)) }
      to = roomAt(m)
      if (to === w.room) to = null
      markRoom(to)
      goal = to ? null : tile ? goalAt(w.room.tree, w, space(), up, x, y) : edgeAt(w, x, y)
      preview.hidden = !goal
      preview.dataset.slot = goal ? goal.side ?? goal.slot : ''
      preview.textContent = goal?.side === 'middle' ? t('addTab') : ''
      if (goal) Object.assign(preview.style, { left: goal.box.x + 'px', top: goal.box.y + 'px', width: goal.box.w + 'px', height: goal.box.h + 'px' })
      render()
    }, ok => {
      if (!start) return
      const at = w.drag
      w.drag = null
      w.held = false
      preview.hidden = true
      markRoom(null)
      if (!ok) Object.assign(w, before)
      else if (to) {
        if (!tile) Object.assign(w, at)
        moveTo(w, to, false)
      } else if (tile && goal) {
        const near = goal.near === w.room.tree ? null : goal.near
        w.room.tree = take(w.room.tree, w)
        w.room.tree = join(w.room.tree, w, near ?? w.room.tree, goal.side)
      } else if (!tile) goal ? w.slot = goal.slot : Object.assign(w, at)
      const place = placed(w)
      if (place && w.room === room) place.top = w
      if (!tile) fit(w)
      w.el.offsetWidth // The way to its new place starts from where it was let go.
      w.el.classList.remove('moving')
      render()
    })
  }

  // Keep enough of the title bar in reach.
  function fit(w) {
    const { clientWidth: width, clientHeight: height } = area
    w.w = Math.min(w.w, Math.max(w.app.minW, width - 2 * GAP))
    w.x = Math.max(120 - w.w, Math.min(w.x, width - 120))
    w.y = Math.max(0, Math.min(w.y, height - 60))
  }

  function resize(e, w, dir) {
    if (w.slot || tiled(w) || !wide.matches || e.button !== 0) return
    e.stopPropagation()
    motion.settle(w.el)
    raise(w)
    const r = { x: w.x, y: w.y, w: w.w, h: w.h }
    w.el.classList.add('moving')
    track(e, m => {
      const dx = m.clientX - e.clientX, dy = m.clientY - e.clientY
      if (dir.includes('e')) w.w = Math.max(w.app.minW, r.w + dx)
      if (dir.includes('s')) w.h = Math.max(w.app.minH, r.h + dy)
      if (dir.includes('w')) {
        w.x = Math.max(0, Math.min(r.x + dx, r.x + r.w - w.app.minW))
        w.w = r.x + r.w - w.x
      }
      if (dir.includes('n')) {
        w.y = Math.max(0, Math.min(r.y + dy, r.y + r.h - w.app.minH))
        w.h = r.y + r.h - w.y
      }
      render()
    }, ok => {
      if (!ok) Object.assign(w, r)
      w.el.classList.remove('moving')
      render()
    })
  }

  // --- All windows at once ---

  // The windows of this workspace side by side, and above them every workspace.
  function spread() {
    const list = seen(), n = list.length
    if (!n) return
    const left = 40, from = 184, width = area.clientWidth - 80, height = area.clientHeight - from - (look.hideDock ? 24 : DOCK + 14)
    const ratio = list.reduce((sum, w) => sum + w.now.w / w.now.h, 0) / n
    let best = null
    for (let columns = 1; columns <= n; columns++) {
      const w = width / columns, tall = height / Math.ceil(n / columns), size = Math.min(w / ratio, tall)
      if (!best || size > best.size) best = { columns, w, tall, size }
    }
    list.forEach((w, i) => {
      const { columns, w: cw, tall } = best, row = Math.floor(i / columns), inRow = Math.min(columns, n - row * columns)
      const scale = Math.min(1, (cw - 32) / w.now.w, (tall - 32) / w.now.h)
      const x = left + (width - inRow * cw) / 2 + (i % columns) * cw + (cw - w.now.w * scale) / 2
      const y = from + row * tall + (tall - w.now.h * scale) / 2
      w.el.style.transform = `translate(${x - w.now.x}px, ${y - w.now.y}px) scale(${scale})`
    })
  }
  function drawStrip() {
    const width = 176, k = width / area.clientWidth
    strip.replaceChildren(...rooms.map((q, n) => {
      const own = all().filter(w => w.room === q && !w.min), boxes = places(q.tree, space(), up)
      const picture = h('canvas', { width: width * 2, height: Math.round(area.clientHeight * k * 2) })
      picture.getContext('2d').drawImage(wallpaper, 0, 0, picture.width, picture.height)
      const boxOf = w => w.slot === 'max' ? whole() : placed(w) ? placed(w).top === w ? boxes.get(placed(w)) : null : w.now
      return h('button', { type: 'button', 'data-room': n, 'aria-current': q === room ? 'true' : null,
        onClick: () => q === room ? overview(false) : goRoom(q) },
      h('span', { class: 'mini-desk' }, picture, own.sort((a, b) => a.z - b.z).map(w => {
        const r = boxOf(w)
        return r && h('i', { style: { left: r.x * k + 'px', top: r.y * k + 'px', width: r.w * k + 'px', height: r.h * k + 'px' } },
          h('img', { src: iconOf(w.app.id), alt: '', width: 20, height: 20 }))
      }), own.length ? null : icon(PLUS, { size: 22 })),
      h('span', { class: 'strip-name', text: own.length || q === room ? t('room', { n: n + 1 }) : t('roomNew') }))
    }))
  }
  function overview(on = !over) {
    if (!wide.matches) on = false
    room.bare = false
    over = on
    render()
    if (!on) focus()
    else strip.querySelector('[aria-current]')?.focus({ preventScroll: true })
  }
  // The windows themselves do not take part while they are small. A press chooses one or carries
  // it to another workspace.
  area.addEventListener('pointerdown', e => {
    if (!over || e.button !== 0) return
    e.preventDefault()
    const w = seen().sort((a, b) => b.z - a.z).find(w => {
      const r = w.el.getBoundingClientRect()
      return e.clientX > r.left && e.clientX < r.right && e.clientY > r.top && e.clientY < r.bottom
    })
    let moved = false, to = null
    track(e, m => {
      if (!w || !moved && Math.hypot(m.clientX - e.clientX, m.clientY - e.clientY) < 5) return
      moved = true
      w.el.classList.add('moving')
      Object.assign(w.el.style, { zIndex: 4e6, translate: `${m.clientX - e.clientX}px ${m.clientY - e.clientY}px` })
      to = roomAt(m)
      markRoom(to)
    }, ok => {
      w?.el.classList.remove('moving')
      markRoom(null)
      if (ok && !moved) {
        over = false
        if (w) raise(w)
        render()
        return focus()
      }
      if (ok && to) moveTo(w, to, false)
      render()
    })
  }, true)

  // --- Opening and closing ---

  function open(id, arg, ctx) {
    const app = apps().find(a => a.id === id)
    let w = wins[id]
    over = false
    if (!w) {
      const r = space(), n = seen().length
      const width = Math.min(app.w, r.w), height = Math.max(app.minH, Math.min(app.h, r.h))
      const step = (from, by, free) => Math.min(from + n * by, Math.max(0, free))
      w = wins[id] = { app, room, w: width, h: height, x: r.x + step(32, 44, r.w - width), y: r.y + step(16, 34, r.h - height),
        z: 0, min: false, slot: '', float: false }
      build(w)
      w.el.classList.add('moving')
      w.inst = app.make(w.body, { ...ctx, close: () => close(id), frame: parts => frame(w, parts) }, arg)
      raise(w)
      w.el.offsetWidth
      w.el.classList.remove('moving')
    } else {
      if (arg !== undefined) w.inst.open?.(arg)
      raise(w)
      render()
    }
    return w
  }

  function close(id) {
    const w = wins[id]
    if (!w) return false
    if (w.inst.dirty?.() && !window.confirm(t('keyDiscard'))) return false
    stop?.()
    w.inst.dispose?.()
    motion.settle(w.el)
    w.el.remove()
    w.room.tree = take(w.room.tree, w)
    delete wins[id]
    render()
    if (active()) focus()
    else dockButton(id).focus({ preventScroll: true })
    return true
  }

  function build(w) {
    const name = t(w.app.id)
    const button = (cls, label, title, d, onClick) => h('button', { type: 'button', class: `wc ${cls}`, 'aria-label': label, title, onClick },
      d ? icon(d, { size: 12, box: 14, stroke: 1.6 }) : null)
    w.maxButton = button('wm', '', '', null, () => maximize(w))
    const bar = h('div', { class: 'bar' },
      h('img', { src: iconOf(w.app.id), alt: '', draggable: 'false', width: 20, height: 20 }), h('span', { class: 'win-title', text: name }),
      hint(button('', t('minimizeA', { name }), t('minimize'), PATHS.minimize, () => minimize(w)), 'minimize'),
      w.maxButton,
      hint(button('wx', t('closeA', { name }), t('close'), PATHS.close, () => close(w.app.id)), 'close'))
    w.tabs = h('div', { class: 'tabs', role: 'tablist', 'aria-label': t('tabs'), hidden: true })
    w.body = h('div', { class: 'win-body' })
    w.el = h('section', { class: 'win' + (w.app.night ? ' night' : ''), tabindex: -1, 'aria-label': name, 'data-app': w.app.id },
      h('div', { class: 'wi' }, w.tabs, bar, w.body))
    w.el.addEventListener('pointerdown', () => { if (!over) raise(w) })
    w.el.addEventListener('focusin', e => {
      if (w.body.contains(e.target)) w.last = e.target
      if (!w.el.inert && !w.min) raise(w)
    })
    grip(w, bar)
    for (const dir of ['n', 's', 'e', 'w', 'nw', 'ne', 'sw', 'se'])
      w.el.append(h('div', { class: `rz rz-${dir}`, 'aria-hidden': 'true', onPointerdown: e => resize(e, w, dir) }))
    area.append(w.el)
  }
  function grip(w, el) {
    const free = e => !e.target.closest('button, input, select, textarea, a, label')
    el.classList.add('grip')
    el.addEventListener('pointerdown', e => drag(e, w))
    el.addEventListener('dblclick', e => { if (free(e)) maximize(w) })
    el.addEventListener('contextmenu', e => { if (free(e)) menu(e, w.app.id) })
  }
  // An app that has a row of its own at the top gives it as the title bar, and a column beside it
  // for the name. The buttons of the window then stand at the end of that row.
  function frame(w, { bar, side }) {
    w.el.classList.add('joined')
    for (const el of new Set([side, bar])) if (el) grip(w, el)
    bar?.classList.add('win-bar')
    ;(side ?? bar).prepend(h('span', { class: 'win-name', 'aria-hidden': 'true', text: t(w.app.id) }))
  }

  let calm
  window.addEventListener('resize', () => {
    stop?.()
    area.classList.add('still')
    clearTimeout(calm)
    calm = setTimeout(() => area.classList.remove('still'), 120)
    if (!wide.matches) over = false
    for (const w of all()) {
      if (w.slot && w.slot !== 'max' && !canTile(w)) w.slot = ''
      if (wide.matches) fit(w)
    }
    render()
  }, { signal: listeners.signal })

  return {
    area, strip, wins, render, active, raise, focus, minimize, maximize, toSide, setTiles, moveTo, goRoom, go, trade,
    toggleDesktop, cycle, arrangement, overview, open, close,
    get rooms() { return rooms },
    get room() { return room },
    get over() { return over },
    get bare() { return room.bare },
    get wide() { return wide.matches },
    canTile, seen,
    show(on) {
      shown = on
      over = false
      render('page')
    },
    dispose() {
      listeners.abort()
      stop?.()
      clearTimeout(calm)
      motion.dispose()
      for (const w of all()) w.inst.dispose?.()
    },
  }
}
