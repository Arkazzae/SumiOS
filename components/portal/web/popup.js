// The panels that open over the desktop: the applications, the search, the state of the Cardputer
// and the month. One at a time, and a press outside or Esc closes it.
export function makePopups(desk) {
  let now = null

  function close(restore = true) {
    if (!now) return
    const { box, button, origin, listeners, closed } = now
    now = null
    listeners.abort()
    box.remove()
    button?.setAttribute('aria-expanded', 'false')
    closed?.()
    if (restore && origin?.isConnected) origin.focus({ preventScroll: true })
  }

  // Opens the box, or closes it when it is already there. `place` puts it under its button.
  function toggle(box, { button = null, under = false, closed } = {}) {
    const same = now?.box === box || button && now?.button === button
    close(same)
    if (same) return false
    const listeners = new AbortController(), options = { capture: true, signal: listeners.signal }
    now = { box, button, origin: button ?? document.activeElement, listeners, closed }
    button?.setAttribute('aria-expanded', 'true')
    desk.append(box)
    if (under) {
      const at = button.getBoundingClientRect()
      box.style.top = at.bottom + 5 + 'px'
      box.style.right = Math.max(8, Math.min(innerWidth - at.right, innerWidth - box.offsetWidth - 8)) + 'px'
    }
    document.addEventListener('pointerdown', e => {
      if (!box.contains(e.target) && !button?.contains(e.target)) close(false)
    }, options)
    document.addEventListener('keydown', e => {
      if (e.key !== 'Escape' || e.defaultPrevented || e.isComposing || desk.querySelector('[role=menu], dialog[open]')) return
      e.preventDefault()
      e.stopPropagation()
      close()
    }, options)
    return true
  }
  return { toggle, close, get open() { return now?.box ?? null } }
}
