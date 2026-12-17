// Paint in the browser, on the device's canvas: 240 x 135 and its 16 colours, saved in /drawings
// as the same 4-bit BMP the device's Paint writes.
import { bytes, cleanName, freeName, list, put, request } from './api.js'
import { decode, encode, nearest, PALETTE, W, H, WHITE } from './bmp.js'
import { cardChanged, localNow } from './device.js'
import { h, icon } from './dom.js'
import { errorText, t, when } from './i18n.js'

const TOOLS = [
  ['pencil', 'M4 20l4-1L19 8l-3-3L5 16l-1 4zM14 7l3 3'],
  ['brush', 'M18 3l3 3-8 8-3-3 8-8zM10 11c-3 0-5 2-5 5v3h3c3 0 5-2 5-5'],
  ['spray', 'M7 11h7v10H7zM9 11V8h3v3M16 6h.01M19 4h.01M19 8h.01M21.5 6h.01'],
  ['fill', 'M18 11l-7-7-8 8 7 7 8-8zM3 12h15M20.5 15s2 2.4 2 3.8a2 2 0 0 1-4 0c0-1.4 2-3.8 2-3.8z'],
  ['eraser', 'M15 4l5 5-10 10H6l-3-3L15 4zM9 10l5 5M10 20h11'],
  ['pick', 'M18 3.5a2.1 2.1 0 0 1 3 3L18 9.5l-3-3 3-3zM15 6.5l-9 9-1 3.5 3.5-1 9-9'],
]
const SIZES = [1, 2, 4, 8]
const hex = c => '#' + c.toString(16).padStart(6, '0')
const rgb = c => [c >> 16, c >> 8 & 255, c & 255]

export function makePaint(body, ctx, first) {
  let pixels = new Uint8Array(W * H).fill(WHITE)
  let tool = 'brush', colour = 2, sz = 2, drawing = false, last = null
  let file = null // {name, time} of the drawing on the card, null for a new one.
  let undos = [], redos = [], drawings = []

  const canvas = h('canvas', { width: W, height: H, class: 'paint-canvas', 'aria-label': t('canvas'), role: 'img' })
  const c2d = canvas.getContext('2d'), image = c2d.createImageData(W, H)
  const status = h('div', { class: 'quiet small', role: 'status', 'aria-live': 'polite' })
  const nameInput = h('input', { class: 'field paint-name', 'aria-label': t('drawingName'), maxlength: 120 })
  const undoButton = h('button', { type: 'button', class: 'ib big', 'aria-label': t('undo'), title: t('undo'), onClick: undo }, icon('M9 14L4 9l5-5M4 9h11a5 5 0 0 1 0 10h-3', { size: 20, box: 24, stroke: 1.8 }))
  const redoButton = h('button', { type: 'button', class: 'ib big', 'aria-label': t('redo'), title: t('redo'), onClick: redo }, icon('M15 14l5-5-5-5M20 9H9a5 5 0 0 0 0 10h3', { size: 20, box: 24, stroke: 1.8 }))
  const openSelect = h('select', { class: 'field', 'aria-label': t('openDrawing'), onChange: () => {
    if (openSelect.value) open(`/drawings/${openSelect.value}`)
    openSelect.value = ''
  } })
  const photo = h('input', { type: 'file', accept: 'image/*', class: 'sr', onChange: () => {
    if (photo.files[0]) insertPhoto(photo.files[0])
    photo.value = ''
  } })
  const toolButtons = {}, swatches = [], sizeButtons = {}
  const colourName = h('span', { class: 'strong' })
  let note = ''

  // The palette as the words of ImageData, which keeps its bytes as R, G, B, A.
  const words = Uint32Array.from(PALETTE, c => (0xff000000 | (c & 255) << 16 | (c >> 8 & 255) << 8 | c >> 16) >>> 0)
  const shown = new Uint32Array(image.data.buffer)
  function paint() {
    for (let i = 0; i < W * H; i++) shown[i] = words[pixels[i]]
    c2d.putImageData(image, 0, 0)
  }
  function renderUi() {
    for (const [id] of TOOLS) toolButtons[id].setAttribute('aria-pressed', String(tool === id))
    swatches.forEach((s, i) => s.setAttribute('aria-pressed', String(colour === i)))
    for (const n of SIZES) sizeButtons[n].setAttribute('aria-pressed', String(sz === n))
    colourName.textContent = t('colours')[colour]
    undoButton.disabled = !undos.length
    redoButton.disabled = !redos.length
    status.textContent = note || `${t(tool)}, ${t('colours')[colour]}, ${tool === 'pencil' ? 1 : sz} px`
  }
  const say = s => { note = s; renderUi() }

  function snapshot() {
    undos.push(pixels.slice())
    if (undos.length > 30) undos.shift()
    redos = []
    note = ''
  }
  function undo() {
    if (!undos.length) return
    redos.push(pixels)
    pixels = undos.pop()
    paint()
    say('')
  }
  function redo() {
    if (!redos.length) return
    undos.push(pixels)
    pixels = redos.pop()
    paint()
    say('')
  }

  const set = (x, y, c) => { if (x >= 0 && y >= 0 && x < W && y < H) pixels[y * W + x] = c }
  function dab(x, y) {
    const s = tool === 'pencil' ? 1 : tool === 'eraser' ? sz * 2 : sz
    const c = tool === 'eraser' ? WHITE : colour
    if (tool === 'spray') {
      const r = sz * 3
      for (let k = 0; k < sz * 3; k++) {
        const a = Math.random() * 6.283, d = Math.random() * r
        set(Math.round(x + Math.cos(a) * d), Math.round(y + Math.sin(a) * d), c)
      }
      return
    }
    const o = Math.floor(s / 2)
    for (let dy = 0; dy < s; dy++) for (let dx = 0; dx < s; dx++) set(x - o + dx, y - o + dy, c)
  }
  function line(a, b) {
    const n = Math.max(Math.abs(b.x - a.x), Math.abs(b.y - a.y), 1)
    for (let i = 0; i <= n; i++) dab(Math.round(a.x + (b.x - a.x) * i / n), Math.round(a.y + (b.y - a.y) * i / n))
  }
  function fill(x, y) {
    const from = pixels[y * W + x]
    if (from === colour) return
    const stack = [y * W + x]
    while (stack.length) {
      const i = stack.pop()
      if (pixels[i] !== from) continue
      pixels[i] = colour
      const px = i % W
      if (px > 0) stack.push(i - 1)
      if (px < W - 1) stack.push(i + 1)
      if (i >= W) stack.push(i - W)
      if (i < W * (H - 1)) stack.push(i + W)
    }
  }
  const at = e => {
    const r = canvas.getBoundingClientRect()
    return { x: Math.floor((e.clientX - r.left) * W / r.width), y: Math.floor((e.clientY - r.top) * H / r.height) }
  }
  canvas.addEventListener('pointerdown', e => {
    if (e.button !== 0) return
    const p = at(e)
    if (tool === 'pick') {
      colour = pixels[p.y * W + p.x]
      tool = 'brush'
      return renderUi()
    }
    snapshot()
    if (tool === 'fill') {
      fill(p.x, p.y)
      paint()
      return renderUi()
    }
    canvas.setPointerCapture(e.pointerId)
    drawing = true
    last = p
    dab(p.x, p.y)
    paint()
    renderUi()
  })
  canvas.addEventListener('pointermove', e => {
    if (!drawing) return
    const p = at(e)
    if (tool === 'spray') dab(p.x, p.y)
    else line(last, p)
    last = p
    paint()
  })
  const up = () => { drawing = false; last = null }
  canvas.addEventListener('pointerup', up)
  canvas.addEventListener('pointercancel', up)

  // A photo cut to fill the canvas, then fitted to the palette with Floyd-Steinberg dithering.
  function insertPhoto(f) {
    const url = URL.createObjectURL(f), img = new Image()
    img.onload = () => {
      URL.revokeObjectURL(url)
      snapshot()
      const off = h('canvas', { width: W, height: H }), o = off.getContext('2d')
      const k = Math.max(W / img.width, H / img.height), w = img.width * k, hh = img.height * k
      o.drawImage(img, (W - w) / 2, (H - hh) / 2, w, hh)
      const d = o.getImageData(0, 0, W, H).data, buf = new Float32Array(W * H * 3)
      for (let i = 0; i < W * H; i++) buf.set([d[i * 4], d[i * 4 + 1], d[i * 4 + 2]], i * 3)
      for (let y = 0; y < H; y++) for (let x = 0; x < W; x++) {
        const j = (y * W + x) * 3
        const p = nearest(...[buf[j], buf[j + 1], buf[j + 2]].map(v => Math.max(0, Math.min(255, v))))
        const q = rgb(PALETTE[p]), err = [buf[j] - q[0], buf[j + 1] - q[1], buf[j + 2] - q[2]]
        const push = (dx, dy, f) => {
          const xx = x + dx, yy = y + dy
          if (xx < 0 || xx >= W || yy >= H) return
          const m = (yy * W + xx) * 3
          for (let c = 0; c < 3; c++) buf[m + c] += err[c] * f
        }
        push(1, 0, 7 / 16)
        push(-1, 1, 3 / 16)
        push(0, 1, 5 / 16)
        push(1, 1, 1 / 16)
        pixels[y * W + x] = p
      }
      paint()
      say(t('photoDone'))
    }
    img.onerror = () => URL.revokeObjectURL(url)
    img.src = url
  }

  // --- The card ---

  async function refreshList() {
    try {
      const r = await list('/drawings')
      drawings = r.entries.filter(e => !e.dir && /\.bmp$/i.test(e.name)).sort((a, b) => b.time - a.time)
    } catch {
      drawings = []
    }
    const now = localNow()
    openSelect.replaceChildren(h('option', { value: '', text: t('openDrawing') }),
      ...drawings.map(e => h('option', { value: e.name, text: `${e.name.slice(0, -4)} · ${when(e.time, now)}` })))
    openSelect.disabled = !drawings.length
  }

  async function open(p) {
    try {
      const got = decode(await bytes(p))
      if (!got) return say(t('refused'))
      await refreshList()
      const name = p.split('/').pop()
      snapshot()
      pixels = got
      file = { name, time: drawings.find(e => e.name === name)?.time ?? 0 }
      nameInput.value = name.slice(0, -4)
      paint()
      say('')
    } catch (e) {
      say(errorText(e))
    }
  }

  async function fresh() {
    await refreshList()
    snapshot()
    pixels = new Uint8Array(W * H).fill(WHITE)
    file = null
    nameInput.value = freeName(drawings.map(e => e.name), n => t('drawingN', { n }) + '.bmp').slice(0, -4)
    paint()
    say('')
  }

  async function save(copy) {
    try {
      try { await request('POST', '/api/folder?path=/drawings') } catch (e) { if (e.word !== 'exists') throw e }
      await refreshList()
      let base = cleanName(nameInput.value, 251) || freeName(drawings.map(e => e.name), n => t('drawingN', { n }) + '.bmp').slice(0, -4)
      if (copy) base = freeName(drawings.map(e => e.name.slice(0, -4)), n => `${base} (${t('copySuffix')}${n > 1 ? ' ' + n : ''})`)
      const name = base + '.bmp'
      const same = file && !copy && file.name.toLowerCase() === name.toLowerCase()
      if (!same && drawings.some(e => e.name.toLowerCase() === name.toLowerCase())) return say(t('drawingTaken'))
      const entry = await put(`/drawings/${name}`, new Blob([encode(pixels)], { type: 'image/bmp' }), same ? file.time : undefined)
      file = { name, time: entry.time }
      nameInput.value = base
      await refreshList()
      say(t('savedAt', { path: `/drawings/${name}` }))
      cardChanged('/drawings')
    } catch (e) {
      if (e.word !== 'changed') return say(errorText(e))
      say(t('drawingChanged', { time: when(e.body.time, localNow()) }))
      status.append(' ', h('button', { type: 'button', class: 'link', text: t('saveCopy'), onClick: () => save(true) }))
    }
  }

  // --- The window ---

  const toolbar = h('div', { class: 'paint-tools', role: 'toolbar', 'aria-label': t('tools'), 'aria-orientation': 'vertical' })
  for (const [id, d] of TOOLS) {
    toolButtons[id] = h('button', { type: 'button', class: 'ib big tool', 'aria-label': t(id), title: t(id),
      onClick: () => { tool = id; say('') } }, icon(d, { size: 20, box: 24, stroke: 1.8 }))
    toolbar.append(toolButtons[id])
  }
  const palette = h('div', { class: 'swatches' })
  PALETTE.forEach((c, i) => {
    const s = h('button', { type: 'button', class: 'swatch', style: { background: hex(c) }, 'aria-label': t('colours')[i], title: t('colours')[i],
      onClick: () => {
        colour = i
        if (tool === 'eraser' || tool === 'pick') tool = 'brush'
        say('')
      } })
    swatches.push(s)
    palette.append(s)
  })
  const sizes = h('div', { class: 'segmented', role: 'group', 'aria-label': t('size') })
  for (const n of SIZES) {
    sizeButtons[n] = h('button', { type: 'button', text: `${n} px`, onClick: () => { sz = n; say('') } })
    sizes.append(sizeButtons[n])
  }

  body.classList.add('paint-pane')
  body.append(
    h('div', { class: 'paint-top' }, nameInput, undoButton, redoButton, h('span', { class: 'grow' }),
      openSelect,
      h('button', { type: 'button', class: 'btn', text: t('newDrawing'), onClick: fresh }),
      h('label', { class: 'btn' }, t('photo'), photo),
      h('button', { type: 'button', class: 'btn orange', text: t('saveDevice'), onClick: () => save(false) })),
    h('div', { class: 'paint-main' },
      toolbar,
      h('div', { class: 'paint-stage' }, canvas, status),
      h('div', { class: 'paint-side' },
        h('div', { class: 'side-head' }, h('span', { text: t('colour') }), colourName), palette,
        h('div', { class: 'side-head' }, h('span', { text: t('size') })), sizes,
        h('p', { class: 'quiet small', text: t('paintHint') }))))

  body.addEventListener('keydown', e => {
    if (!(e.ctrlKey || e.metaKey) || e.target.closest('input, select')) return
    if (e.key === 'z' && !e.shiftKey) { e.preventDefault(); undo() }
    if (e.key === 'y' || (e.key === 'z' && e.shiftKey)) { e.preventDefault(); redo() }
  })

  paint()
  renderUi()
  if (first) refreshList().then(() => open(first))
  else fresh().then(() => { undos = []; renderUi() })
  return { open }
}
