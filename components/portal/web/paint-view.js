// The bitmap always stays at device resolution. Zoom and pan move only its presentation.
import { W, H } from './bmp.js'
import { h, icon } from './dom.js'
import { t } from './i18n.js'
import { hint } from './shortcuts.js'

const scales = [1, 2, 3, 4, 6, 8, 12, 16, 24]
const clamp = (x, max) => Math.max(0, Math.min(max, x))

export function makePaintView(canvas, editor) {
  const grid = h('div', { class: 'paint-grid', hidden: true })
  const cursor = h('div', { class: 'paint-cursor', hidden: true })
  const paper = h('div', { class: 'paint-paper' }, canvas, grid, cursor)
  const stage = h('div', { class: 'paint-stage' }, paper)
  const coords = h('span', { class: 'paint-coords', 'aria-hidden': 'true' })
  const control = (id, path, onClick) => hint(h('button', { type: 'button', class: 'ib',
    'aria-label': t(id), onClick }, icon(path, { size: 17 })), id, 'paint')
  const toggle = control('paintGrid', 'M2 2h12v12H2zM6 2v12M10 2v12M2 6h12M2 10h12', () => {
    grid.hidden = !grid.hidden
    toggle.setAttribute('aria-pressed', String(!grid.hidden))
  })
  toggle.setAttribute('aria-pressed', 'false')
  const minus = control('paintOut', 'M3 8h10', () => zoom(-1))
  const plus = control('paintIn', 'M3 8h10M8 3v10', () => zoom(1))
  const fit = control('paintFit', 'M2 6V3h3M11 3h3v3M14 10v3h-3M5 13H2v-3M5 6h6v4H5z', reset)
  const percent = h('span', { class: 'paint-percent' })
  const controls = h('div', { class: 'paint-zoom' }, toggle, minus, percent, plus, fit)
  const thumb = h('canvas', { width: W, height: H })
  const frame = h('span')
  const overview = h('div', { class: 'paint-overview', hidden: true, tabindex: 0,
    role: 'group', 'aria-label': t('paintOverview'), title: t('paintOverview') }, thumb, frame)
  const preview = () => {
    if (!overview.hidden) thumb.getContext('2d').drawImage(canvas, 0, 0)
  }
  let scale = 1, auto = true, cx = W / 2, cy = H / 2, drag

  function position() {
    const w = stage.clientWidth, h = stage.clientHeight
    if (!w || !h) return
    const pad = w < 500 ? 20 : 44
    if (auto) scale = Math.max(.1, Math.min((w - pad) / W, (h - pad) / H))
    const offset = (space, size, target) => size <= space ? (space - size) / 2
      : -clamp(target * scale - space / 2, size - space)
    const left = offset(w, W * scale, cx), top = offset(h, H * scale, cy)
    cx = (w / 2 - left) / scale
    cy = (h / 2 - top) / scale
    Object.assign(paper.style, { left: left + 'px', top: top + 'px',
      width: W * scale + 'px', height: H * scale + 'px' })
    grid.style.opacity = Math.min(.38, scale / 38)
    percent.textContent = Math.round(scale * 100) + '%'
    minus.disabled = scale <= scales[0]
    plus.disabled = scale >= scales.at(-1)
    cursor.hidden = true
    // The navigator shows the uncropped painting and never includes the pixel grid.
    const wasHidden = overview.hidden
    overview.hidden = W * scale <= w && H * scale <= h
    if (wasHidden) preview()
    Object.assign(frame.style, {
      left: Math.max(0, -left / (W * scale)) * 100 + '%', top: Math.max(0, -top / (H * scale)) * 100 + '%',
      width: Math.min(1, w / (W * scale)) * 100 + '%', height: Math.min(1, h / (H * scale)) * 100 + '%',
    })
  }
  function reset() {
    auto = true
    cx = W / 2
    cy = H / 2
    position()
  }
  function zoom(direction, e) {
    if (drag) return
    const next = direction > 0 ? scales.find(n => n > scale + .001) : scales.findLast(n => n < scale - .001)
    if (!next) return
    if (e) {
      // Keep the pixel under the pointer still unless we hit an edge.
      const r = stage.getBoundingClientRect()
      cx += (e.clientX - r.left - r.width / 2) * (1 / scale - 1 / next)
      cy += (e.clientY - r.top - r.height / 2) * (1 / scale - 1 / next)
    }
    auto = false
    scale = next
    position()
  }
  const observer = new ResizeObserver(position)
  observer.observe(stage)
  function navigate(e) {
    const r = overview.getBoundingClientRect()
    cx = (e.clientX - r.left) * W / r.width
    cy = (e.clientY - r.top) * H / r.height
    position()
  }
  overview.addEventListener('pointerdown', e => {
    if (!e.isPrimary || e.button !== 0 || drag) return
    overview.setPointerCapture(e.pointerId)
    navigate(e)
  })
  overview.addEventListener('pointermove', e => { if (overview.hasPointerCapture(e.pointerId)) navigate(e) })
  overview.addEventListener('keydown', e => {
    if (e.altKey || e.ctrlKey || e.metaKey || e.shiftKey) return
    const step = { ArrowLeft: [-1, 0], ArrowRight: [1, 0], ArrowUp: [0, -1], ArrowDown: [0, 1] }[e.key]
    if (!step) return
    e.preventDefault()
    cx += step[0] * stage.clientWidth / (4 * scale)
    cy += step[1] * stage.clientHeight / (4 * scale)
    position()
  })
  stage.addEventListener('wheel', e => {
    if (!e.deltaY || e.metaKey || e.ctrlKey) return
    e.preventDefault()
    zoom(-Math.sign(e.deltaY), e)
  }, { passive: false })

  function at(e) {
    const r = canvas.getBoundingClientRect()
    return { x: clamp(Math.floor((e.clientX - r.left) * W / r.width), W - 1),
      y: clamp(Math.floor((e.clientY - r.top) * H / r.height), H - 1) }
  }
  function hover(e, p) {
    const { tool, size } = editor.pen()
    coords.textContent = p.x + ', ' + p.y
    cursor.hidden = e.pointerType === 'touch' || e.altKey || !['pencil', 'brush', 'eraser', 'spray'].includes(tool)
    if (cursor.hidden) return
    const d = tool === 'spray' ? size * 6 + 1 : size
    Object.assign(cursor.style, { left: (p.x - Math.floor(d / 2)) * scale + 'px',
      top: (p.y - Math.floor(d / 2)) * scale + 'px', width: d * scale + 'px', height: d * scale + 'px',
      borderRadius: tool === 'brush' || tool === 'spray' ? '50%' : '0' })
  }
  function leave() {
    cursor.hidden = true
    coords.textContent = ''
  }
  stage.addEventListener('contextmenu', e => e.preventDefault())
  stage.addEventListener('pointerdown', e => {
    if (drag || !e.isPrimary || e.button > 2) return
    const pan = e.button === 1 || editor.pen().tool === 'paintHand'
    if (!pan && e.target !== canvas) return
    e.preventDefault()
    // Leave the drawing title field so that single-letter tools work right away.
    canvas.focus({ preventScroll: true })
    if (!pan && !editor.start(at(e), e)) return
    drag = { id: e.pointerId, pan, x: e.clientX, y: e.clientY, cx, cy }
    stage.setPointerCapture(e.pointerId)
    stage.classList.toggle('panning', pan)
  })
  stage.addEventListener('pointermove', e => {
    if (!drag && e.target !== canvas) return leave()
    if (drag && drag.id !== e.pointerId) return
    if (drag?.pan) {
      cx = drag.cx - (e.clientX - drag.x) / scale
      cy = drag.cy - (e.clientY - drag.y) / scale
      position()
      return
    }
    const p = at(e)
    hover(e, p)
    if (drag) editor.move(p, e)
  })
  function end(e, cancel) {
    if (!drag || (e && drag.id !== e.pointerId)) return
    const { pan, id } = drag
    drag = null
    if (!pan) editor.end(cancel, e && at(e), e)
    if (stage.hasPointerCapture(id)) stage.releasePointerCapture(id)
    stage.classList.remove('panning')
    leave()
  }
  stage.addEventListener('pointerleave', leave)
  stage.addEventListener('pointerup', e => end(e, false))
  stage.addEventListener('pointercancel', e => end(e, true))
  stage.addEventListener('lostpointercapture', e => end(e, true))
  const cancel = () => end(null, true)
  return {
    stage, coords, controls, reset, cancel, overview, preview,
    commands: { paintGrid: () => toggle.click(), paintFit: reset, paintIn: () => zoom(1), paintOut: () => zoom(-1) },
    dispose() { cancel(); observer.disconnect() },
  }
}
