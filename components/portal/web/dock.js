// Moves icons in the dock and gives every one a menu under a long press. Only positions change:
// app ids, shortcuts and the marks of open windows travel together with the buttons.
const storage = 'sumios.dock'
const id = slot => slot.querySelector('.dt').dataset.shortcut

// `dock` is the whole dock and `list` the part of it whose icons can change places.
export function dockGestures(dock, list) {
  const wide = matchMedia('(min-width: 761px)')
  const listeners = new AbortController()
  const options = { signal: listeners.signal }
  // A window that is not always in the dock keeps its place there while its icon is hidden.
  const all = () => [...list.children]
  const icons = () => all().filter(slot => !slot.hidden)
  const original = all()

  function place(order, remember = true) {
    list.replaceChildren(...order)
    if (!remember) return
    try {
      if (order.every((slot, i) => slot === original[i])) localStorage.removeItem(storage)
      else localStorage.setItem(storage, JSON.stringify(order.map(id)))
    } catch {}
  }

  // An icon the saved order does not know stays behind the one it follows by default.
  try {
    const saved = JSON.parse(localStorage.getItem(storage))
    if (Array.isArray(saved)) {
      const order = [...new Set(saved)].map(key => original.find(slot => id(slot) === key)).filter(Boolean)
      for (const [i, slot] of original.entries())
        if (!order.includes(slot)) order.splice(i ? order.indexOf(original[i - 1]) + 1 : 0, 0, slot)
      place(order, false)
    }
  } catch {}

  let drag, skipClick = false

  function reorder(order, from, to) {
    if (from === to) return
    const item = order[from], next = all().filter(slot => slot !== item)
    next.splice(next.indexOf(order[to]) + (to > from), 0, item)
    place(next)
    item.querySelector('.dt').focus({ preventScroll: true })
  }

  list.addEventListener('keydown', e => {
    const item = e.target.closest('.dock-item')
    if (!item || !e.shiftKey || e.ctrlKey || e.altKey || e.metaKey || !['ArrowLeft', 'ArrowRight'].includes(e.key)) return
    e.preventDefault()
    const order = icons(), from = order.indexOf(item)
    const to = from + (e.key === 'ArrowRight' ? 1 : -1)
    if (order[to]) { reset(); reorder(order, from, to) }
  }, options)

  function reset() {
    if (!drag) return
    const { slot, timer, pointerId, order } = drag
    drag = null
    clearTimeout(timer)
    slot.classList.remove('dragging')
    list.classList.remove('sorting')
    for (const one of order) one.style.removeProperty('--shift')
    if (dock.hasPointerCapture(pointerId)) dock.releasePointerCapture(pointerId)
  }

  dock.addEventListener('pointerdown', e => {
    skipClick = false
    const slot = e.target.closest('.dock-item')
    if (!e.isPrimary || e.button !== 0 || !slot) return
    const order = icons(), from = order.indexOf(slot)
    // A held click or touch is the same menu as a secondary click. A swipe still scrolls.
    const timer = setTimeout(() => {
      skipClick = true
      reset()
      slot.querySelector('.dt').dispatchEvent(new MouseEvent('contextmenu', { bubbles: true, cancelable: true }))
    }, 500)
    drag = { slot, order, from, to: from, timer, x: e.clientX, y: e.clientY, pointerId: e.pointerId }
  }, options)

  dock.addEventListener('pointermove', e => {
    if (!drag || drag.pointerId !== e.pointerId) return
    const { slot, order, from, x, y } = drag
    const dx = e.clientX - x
    if (!drag.moving) {
      if (Math.hypot(dx, e.clientY - y) < 7) return
      clearTimeout(drag.timer)
      if (from < 0 || !wide.matches || e.pointerType !== 'mouse') return reset()
      dock.setPointerCapture(e.pointerId)
      drag.positions = order.map(one => one.offsetLeft - slot.offsetLeft)
      skipClick = drag.moving = true
      slot.classList.add('dragging')
      list.classList.add('sorting')
    }
    const offsets = drag.positions
    const shift = Math.min(offsets.at(-1), Math.max(offsets[0], dx))
    slot.style.setProperty('--shift', shift + 'px')
    const to = offsets.reduce((best, at, i) => Math.abs(at - shift) < Math.abs(offsets[best] - shift) ? i : best, from)
    if (drag.to === to) return
    drag.to = to
    order.forEach((neighbor, i) => {
      if (i === from) return
      const destination = i < from && i >= to ? i + 1 : i > from && i <= to ? i - 1 : i
      neighbor.style.setProperty('--shift', (offsets[destination] - offsets[i]) + 'px')
    })
  }, options)

  window.addEventListener('pointerup', e => {
    if (e.pointerId !== drag?.pointerId) return
    const { order, from, to, moving } = drag
    reset()
    if (moving) reorder(order, from, to)
  }, options)
  dock.addEventListener('pointerleave', () => { if (!drag?.moving) reset() }, options)
  dock.addEventListener('contextmenu', reset, { ...options, capture: true })
  dock.addEventListener('click', e => {
    if (!skipClick || !e.detail) return
    e.preventDefault()
    e.stopPropagation()
    skipClick = false
  }, { ...options, capture: true })
  window.addEventListener('keydown', e => {
    if (!drag || e.key !== 'Escape') return
    e.preventDefault()
    e.stopPropagation()
    reset()
  }, { ...options, capture: true })
  for (const event of ['blur', 'resize', 'pointercancel']) window.addEventListener(event, reset, options)
  return {
    reset,
    restore() { reset(); place(original) },
    get changed() { return all().some((slot, i) => slot !== original[i]) },
    dispose() { listeners.abort(); reset() },
  }
}
