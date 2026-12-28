// Reordering changes positions only. App IDs, shortcut bindings and the markers
// for running windows travel together with the original buttons.
const storage = 'sumios.dock'
const id = slot => slot.querySelector('.dt').dataset.shortcut

export function dockGestures(dock) {
  const reduce = matchMedia('(prefers-reduced-motion: reduce)')
  const wide = matchMedia('(min-width: 761px)')
  const listeners = new AbortController()
  const options = { signal: listeners.signal }
  const divider = dock.querySelector('.dock-sep')
  // A window that is not always in the dock keeps its place there while its icon is hidden.
  const all = () => [...dock.querySelectorAll('.dock-item')]
  const icons = () => all().filter(slot => !slot.hidden)
  const original = all()

  function place(order, remember = true) {
    divider.hidden = id(order.at(-1)) !== 'terminal'
    dock.replaceChildren(...order.slice(0, -1), divider, order.at(-1))
    if (remember) {
      try { localStorage.setItem(storage, JSON.stringify(order.map(id))) } catch {}
    }
  }

  try {
    const saved = JSON.parse(localStorage.getItem(storage))
    if (Array.isArray(saved)) {
      const byId = new Map(original.map(slot => [id(slot), slot]))
      place([...new Set([...saved.map(key => byId.get(key)).filter(Boolean), ...original])], false)
    }
  } catch {}

  // Magnify from the original slot centers. Transformed icons must not feed back
  // into the next hit calculation. Shift neighbors by the extra width on their side.
  const slots = () => [...dock.children].filter(slot => !slot.hidden)
  let frame, pointer
  function magnify() {
    frame = null
    const cells = slots()
    const x = pointer - dock.getBoundingClientRect().left
    const size = cells[0].offsetWidth
    if (!size) return
    const extra = cells.map(slot => {
      if (!slot.classList.contains('dock-item')) return 0
      const distance = Math.abs(x - slot.offsetLeft - size / 2) / size
      return .26 * size * (1 + Math.cos(Math.PI * Math.min(1, distance / 2.45)))
    })
    const growth = extra.reduce((a, b) => a + b, 0)
    dock.style.setProperty('--spread', 1 + growth / dock.offsetWidth)
    let dx = -growth / 2
    cells.forEach((slot, i) => {
      slot.style.setProperty('--shift', (dx + extra[i] / 2) + 'px')
      slot.style.setProperty('--zoom', 1 + extra[i] / size)
      slot.style.setProperty('--lift', extra[i] + 'px')
      dx += extra[i]
    })
  }
  function flatten() {
    if (frame != null) cancelAnimationFrame(frame)
    frame = null
    dock.style.removeProperty('--spread')
    for (const slot of dock.children) {
      for (const key of ['--shift', '--zoom', '--lift']) slot.style.removeProperty(key)
    }
  }

  let drag, skipClick = false

  function reorder(order, from, to) {
    if (from === to) return
    const item = order[from], next = all().filter(slot => slot !== item)
    next.splice(next.indexOf(order[to]) + (to > from), 0, item)
    place(next)
    item.querySelector('.dt').focus({ preventScroll: true })
  }

  dock.addEventListener('keydown', e => {
    const item = e.target.closest('.dock-item')
    if (!item || !e.shiftKey || e.ctrlKey || e.altKey || e.metaKey || !['ArrowLeft', 'ArrowRight'].includes(e.key)) return
    e.preventDefault()
    const order = icons(), from = order.indexOf(item)
    const to = from + (e.key === 'ArrowRight' ? 1 : -1)
    if (order[to]) { reset(); reorder(order, from, to) }
  }, options)

  function reset() {
    flatten()
    if (!drag) return
    const { slot, timer, pointerId } = drag
    drag = null
    clearTimeout(timer)
    slot.classList.remove('dragging')
    if (dock.hasPointerCapture(pointerId)) dock.releasePointerCapture(pointerId)
  }

  dock.addEventListener('pointerdown', e => {
    skipClick = false
    const slot = e.target.closest('.dock-item')
    if (!e.isPrimary || e.button !== 0 || !slot) return
    const order = icons(), from = order.indexOf(slot)
    // A held click/touch is the same menu as a secondary click. A swipe still scrolls.
    const timer = setTimeout(() => {
      skipClick = true
      reset()
      slot.querySelector('.dt').dispatchEvent(new MouseEvent('contextmenu', { bubbles: true, cancelable: true }))
    }, 500)
    drag = { slot, order, from, to: from, timer, x: e.clientX, y: e.clientY, pointerId: e.pointerId }
  }, options)

  dock.addEventListener('pointermove', e => {
    if (drag && drag.pointerId === e.pointerId) {
      const { slot, order, from, x, y } = drag
      const dx = e.clientX - x
      if (!drag.moving) {
        if (Math.hypot(dx, e.clientY - y) < 7) return
        clearTimeout(drag.timer)
        if (!wide.matches || e.pointerType !== 'mouse') return reset()
        dock.setPointerCapture(e.pointerId)
        const base = slot.offsetLeft
        drag.start = slot.getBoundingClientRect().left - dock.getBoundingClientRect().left - base
        drag.positions = order.map(it => it.offsetLeft - base)
        skipClick = drag.moving = true
        flatten()
        slot.classList.add('dragging')
      }
      const offsets = drag.positions
      const shift = Math.min(offsets.at(-1), Math.max(offsets[0], dx + drag.start))
      slot.style.setProperty('--shift', shift + 'px')
      const to = offsets.reduce((best, at, i) => Math.abs(at - shift) < Math.abs(offsets[best] - shift) ? i : best, from)
      if (drag.to === to) return
      drag.to = to
      order.forEach((neighbor, i) => {
        if (i === from) return
        const destination = i < from && i >= to ? i + 1 : i > from && i <= to ? i - 1 : i
        neighbor.style.setProperty('--shift', (offsets[destination] - offsets[i]) + 'px')
      })
      return
    }
    if (e.pointerType !== 'mouse' || e.buttons || !wide.matches || reduce.matches) return
    pointer = e.clientX
    frame ??= requestAnimationFrame(magnify)
  }, options)

  window.addEventListener('pointerup', e => {
    if (e.pointerId !== drag?.pointerId) return
    const { order, from, to, moving, timer } = drag
    clearTimeout(timer)
    if (!moving) { drag = null; return }
    reset()
    reorder(order, from, to)
  }, options)
  dock.addEventListener('pointerleave', () => { if (!drag?.moving) reset() }, options)
  dock.addEventListener('contextmenu', () => { if (drag) reset() }, { ...options, capture: true })
  dock.addEventListener('click', e => {
    if (skipClick && e.detail) {
      e.preventDefault()
      e.stopPropagation()
      skipClick = false
    }
  }, { ...options, capture: true })
  window.addEventListener('keydown', e => {
    if (drag && e.key === 'Escape') {
      e.preventDefault()
      e.stopPropagation()
      reset()
    }
  }, { ...options, capture: true })
  for (const event of ['blur', 'resize', 'pointercancel']) window.addEventListener(event, reset, options)
  reduce.addEventListener('change', reset, options)
  return {
    reset,
    restore() { reset(); place(original) },
    get changed() { return all().some((slot, i) => slot !== original[i]) },
    dispose() { listeners.abort(); reset() },
  }
}
