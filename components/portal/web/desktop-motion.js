// Window state and focus change immediately. Only the visible journey to/from
// the dock is transient. A second action starts at the current on-screen rect.
export function desktopMotion(dock) {
  const reduce = matchMedia('(prefers-reduced-motion: reduce)')
  const wide = matchMedia('(min-width: 761px)')
  const listeners = new AbortController()
  const options = { signal: listeners.signal }
  const moving = new Map()
  const enabled = () => wide.matches && !reduce.matches && !!Element.prototype.animate

  function settle(el) {
    const animation = moving.get(el)
    if (!animation) return
    moving.delete(el)
    animation.cancel()
    el.hidden = el.inert
  }

  function box(el) {
    const r = el.getBoundingClientRect()
    return { x: r.left + r.width / 2, y: r.top + r.height / 2, width: r.width, height: r.height,
      opacity: moving.has(el) ? Number(getComputedStyle(el).opacity) : 1 }
  }

  function play(el, start, end, frame, duration, leaving = false) {
    const key = r => ({
      transform: 'translate(' + (r.x - frame.x) + 'px,' + (r.y - frame.y) + 'px) scale(' +
        r.width / frame.width + ',' + r.height / frame.height + ')',
      opacity: r.opacity,
    })
    const animation = el.animate([key(start), key(end)], {
      duration, fill: 'both', easing: leaving ? 'cubic-bezier(.36,.03,.35,1)' : 'cubic-bezier(.18,.8,.24,1)',
    })
    moving.set(el, animation)
    animation.onfinish = () => { if (moving.get(el) === animation) settle(el) }
  }

  function show(w, visible, button, why) {
    const { el, shown } = w
    w.shown = visible
    if (why !== 'page' && visible === shown) return
    const animate = why !== 'page' && enabled() && !dock.hidden
    const current = animate && moving.has(el) && box(el)
    settle(el)
    el.inert = !visible
    el.hidden = !visible && !animate
    if (!animate) return
    const frame = box(el)
    if (!frame.width || !frame.height) { el.hidden = !visible; return }
    // A brand new window only needs a small lift. Restoring a minimized window
    // should clearly point back to its icon. Show Desktop clears the workspace as a group.
    let away
    if (shown === undefined) {
      away = { ...frame, y: frame.y + 16, width: frame.width * .96, height: frame.height * .96 }
    } else if (why === 'desktop') {
      away = { ...frame, x: frame.x + (frame.x < innerWidth / 2 ? -1 : 1) * Math.min(frame.width * .32, 240) }
    } else {
      const icon = box(button)
      const scale = Math.min(.25, icon.width / Math.max(frame.width, frame.height))
      away = { ...icon, width: frame.width * scale, height: frame.height * scale }
    }
    away.opacity = 0
    const duration = shown === undefined ? 155 : why === 'desktop' ? 185 : 230
    play(el, current || (visible ? away : frame), visible ? frame : away, frame, duration, !visible)
  }

  function reframe(el, layout) {
    const start = enabled() && !el.hidden && box(el)
    settle(el)
    layout()
    if (start && !el.hidden) {
      const frame = box(el)
      if (frame.width && frame.height) play(el, start, frame, frame, 195)
    }
  }

  function finish() {
    for (const el of moving.keys()) settle(el)
  }
  window.addEventListener('resize', finish, options)
  reduce.addEventListener('change', finish, options)
  return { show, reframe, settle, dispose() { listeners.abort(); finish() } }
}
