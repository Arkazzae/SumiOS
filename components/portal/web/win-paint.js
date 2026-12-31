// Paint in the browser, on the device's canvas: 240 x 135 and its 16 colours, saved in /drawings
// as the same 4-bit BMP the device's Paint writes.
import { bytes, cleanName, freeName, list, put, request } from './api.js'
import { decode, encode, nearest, PALETTE, W, H, WHITE } from './bmp.js'
import { cardChanged, localNow } from './device.js'
import { download, h, icon, PATHS } from './dom.js'
import { errorText, t, when } from './i18n.js'
import { constrain, fill, shape, stroke } from './paint-raster.js'
import { makePaintView } from './paint-view.js'
import { hint } from './shortcuts.js'

const TOOLS = [
  ['pencil', 'M4 20l5-1L21 7l-4-4L5 15l-1 5zM14 6l4 4M5 15l4 4'],
  ['brush', 'M10 12l8-9a2 2 0 0 1 3 3l-9 9M10 12c-6-1-4 6-8 7 6 3 12 0 10-4z'],
  ['spray', 'M5 11h10v10H5zM8 11V7h4v4M15 5h.2M19 3h.2M19 7h.2M22 5h.2'],
  ['eraser', 'M15 4l5 5-10 10H6l-3-3L15 4zM9 10l5 5M10 20h11'],
  ['fill', 'M18 11l-7-7-8 8 7 7 8-8zM3 12h15M6 2l6 6M20 14s2 2.4 2 3.8a2 2 0 0 1-4 0C18 16.4 20 14 20 14z'],
  ['pick', 'M18 3.5a2.1 2.1 0 0 1 3 3L18 9.5l-3-3 3-3zM15 6.5l-9 9-1 3.5 3.5-1 9-9M13 5l6 6'],
  ['paintLine', 'M5 19L19 5M3 17h4v4H3zM17 3h4v4h-4z'],
  ['paintRect', 'M3 5h18v14H3z'],
  ['paintEllipse', 'M2.5 12a9.5 7.5 0 1 0 19 0a9.5 7.5 0 1 0-19 0'],
  ['paintHand', 'M7 13V6a1.5 1.5 0 0 1 3 0v5-7a1.5 1.5 0 0 1 3 0v7-6a1.5 1.5 0 0 1 3 0v7-4a1.5 1.5 0 0 1 3 0v7c0 4-2 7-6 7h-1c-3 0-5-2-7-5l-2-4c-1-2 1-3 2-2l2 2z'],
]
const SIZES = [1, 2, 4, 8]
const SHAPES = ['paintLine', 'paintRect', 'paintEllipse']
const hex = c => '#' + c.toString(16).padStart(6, '0').toUpperCase()
const rgb = c => [c >> 16, c >> 8 & 255, c & 255]
const blank = () => new Uint8Array(W * H).fill(WHITE)
const different = (a, b) => a.some((c, i) => c !== b[i])

export function makePaint(body, { menu, frame }, first) {
  let pixels = blank(), savedPixels = pixels.slice(), savedName = ''
  let tool = 'brush', previous = 'brush', colour = 2, secondary = WHITE, sz = 2, pencilSize = 1, solid = false
  let file = null, busy = false, drawing, note = ''
  let undos = [], redos = [], drawings = []
  const canvas = h('canvas', { width: W, height: H, class: 'paint-canvas', tabindex: -1,
    'aria-label': t('canvas'), role: 'img' })
  const c2d = canvas.getContext('2d'), image = c2d.createImageData(W, H)
  const status = h('div', { class: 'paint-status', role: 'status' })
  const alert = h('div', { class: 'paint-alert', role: 'alert', hidden: true })
  const nameInput = h('input', { class: 'paint-name', 'aria-label': t('drawingName'), maxlength: 120, onInput: () => say('') })
  const changed = h('span', { class: 'paint-changed', title: t('unsaved'), 'aria-label': t('unsaved') })
  const dirty = () => savedName !== nameInput.value || different(pixels, savedPixels)
  const discard = () => !busy && !drawing && (!dirty() || window.confirm(t('keyDiscard')))
  const size = () => tool === 'pencil' ? pencilSize : sz
  const canFill = () => tool === 'paintRect' || tool === 'paintEllipse'
  const pen = second => ({ tool, size: size(), solid,
    colour: tool === 'eraser' ? WHITE : second ? secondary : colour })
  const view = makePaintView(canvas, { pen, start, move, end })

  const toolButtons = {}, swatches = [], sizeButtons = {}
  const colourName = h('strong'), colourHex = h('span')
  const front = h('span'), back = h('span')
  const tip = h('p', { class: 'paint-tip' })
  const button = (id, path, onClick) => hint(h('button', { type: 'button', class: 'ib',
    'aria-label': t(id), onClick }, icon(path, { size: 19, box: 24, stroke: 1.8 })), id, 'paint')
  const undoButton = button('undo', 'M9 14L4 9l5-5M4 9h11a5 5 0 0 1 0 10h-3', undo)
  const redoButton = button('redo', 'M15 14l5-5-5-5M20 9H9a5 5 0 0 0 0 10h3', redo)
  const openSelect = h('select', { 'aria-label': t('openDrawing'), onChange: () => {
    if (openSelect.value) open('/drawings/' + openSelect.value)
    openSelect.value = ''
    canvas.focus({ preventScroll: true })
  } })
  const photo = h('input', { type: 'file', accept: 'image/*', hidden: true, onChange: () => {
    if (photo.files[0]) insertPhoto(photo.files[0])
    photo.value = ''
  } })

  // The palette as the words of ImageData, which keeps its bytes as R, G, B, A.
  const words = Uint32Array.from(PALETTE, c => (0xff000000 | (c & 255) << 16 | (c >> 8 & 255) << 8 | c >> 16) >>> 0)
  const shown = new Uint32Array(image.data.buffer)
  function paint() {
    for (let i = 0; i < W * H; i++) shown[i] = words[pixels[i]]
    c2d.putImageData(image, 0, 0)
    view.preview()
  }
  function renderUi() {
    for (const [id] of TOOLS) toolButtons[id].setAttribute('aria-pressed', String(tool === id))
    swatches.forEach((s, i) => {
      s.setAttribute('aria-pressed', String(colour === i))
      s.classList.toggle('secondary', i === secondary)
    })
    for (const n of SIZES) sizeButtons[n].setAttribute('aria-pressed', String(size() === n))
    view.stage.classList.toggle('hand', tool === 'paintHand')
    colourName.textContent = t('colours')[colour]
    colourHex.textContent = hex(PALETTE[colour])
    front.style.backgroundColor = hex(PALETTE[colour])
    back.style.backgroundColor = hex(PALETTE[secondary])
    undoButton.disabled = busy || !undos.length
    redoButton.disabled = busy || !redos.length
    for (const el of [nameInput, newButton, importButton, saveButton, more]) el.disabled = busy
    openSelect.disabled = busy || !drawings.length
    changed.hidden = !dirty()
    mode.hidden = !canFill()
    solidButton.setAttribute('aria-pressed', String(solid))
    sizes.hidden = ['pick', 'fill', 'paintHand'].includes(tool) || (canFill() && solid)
    tip.textContent = t(tool === 'paintLine' ? 'paintLineTip' : canFill() ? 'paintShapeTip' :
      tool === 'paintHand' ? 'paintPanTip' : 'paintTip')
    status.title = status.textContent = note || t(tool) + (sizes.hidden ? '' : ' · ' + size() + ' px')
  }
  const say = s => { alert.hidden = true; note = s; renderUi() }
  function warn(text, copy = false) {
    say('')
    alert.replaceChildren(h('span', { text }))
    if (copy) alert.append(hint(h('button', { type: 'button', class: 'link',
      text: t('saveCopy'), onClick: () => save(true) }), 'saveCopy', 'paint'))
    alert.append(h('button', { type: 'button', class: 'ib', 'aria-label': t('close'),
      onClick: () => { alert.hidden = true } }, icon(PATHS.close, { box: 14 })))
    alert.hidden = false
  }

  // A drag is one history entry, regardless of how many previews were painted.
  function commit(before) {
    if (different(before, pixels)) {
      undos.push(before)
      if (undos.length > 50) undos.shift()
      redos = []
    }
    say('')
  }
  function undo() {
    if (!undos.length || busy || drawing) return
    redos.push(pixels)
    pixels = undos.pop()
    paint()
    say('')
  }
  function redo() {
    if (!redos.length || busy || drawing) return
    undos.push(pixels)
    pixels = redos.pop()
    paint()
    say('')
  }
  function clear() {
    const before = pixels
    pixels = blank()
    paint()
    commit(before)
  }
  function selectTool(id) {
    if (drawing) return
    if (tool !== 'pick' && tool !== 'eraser' && tool !== 'paintHand') previous = tool
    tool = id
    say('')
  }
  function choose(i, second) {
    if (second) secondary = i
    else colour = i
    if (tool === 'eraser' || tool === 'pick') tool = previous
    say('')
  }
  function start(p, e) {
    if (busy) return false
    const second = e.button === 2 || e.ctrlKey
    if (tool === 'pick' || e.altKey) {
      choose(pixels[p.y * W + p.x], second)
      return false
    }
    const before = pixels.slice(), ink = pen(second)
    if (tool === 'fill') {
      fill(pixels, p, ink.colour)
      paint()
      commit(before)
      return false
    }
    drawing = { before, ink, anchor: p, last: p, shape: SHAPES.includes(tool) }
    if (drawing.shape) shape(pixels, p, p, ink)
    else stroke(pixels, p, p, ink)
    paint()
    return true
  }
  function move(p, e) {
    const { anchor, last, before, ink } = drawing
    if (drawing.shape) {
      pixels.set(before)
      shape(pixels, anchor, e.shiftKey ? constrain(anchor, p, ink.tool === 'paintLine') : p, ink)
    } else stroke(pixels, last, p, ink)
    drawing.last = p
    paint()
  }
  function end(cancel, p, e) {
    const { before, last } = drawing
    if (cancel) { pixels = before; paint() }
    else if (drawing.shape || last.x !== p.x || last.y !== p.y) move(p, e)
    drawing = null
    if (!cancel) commit(before)
  }
  canvas.addEventListener('keydown', e => {
    if (e.key === 'Escape' && drawing) { e.preventDefault(); view.cancel() }
  })

  // A photo cut to fill the canvas, then fitted to the palette with Floyd-Steinberg dithering.
  function insertPhoto(f) {
    if (busy || drawing) return
    busy = true
    say(t('loading'))
    const url = URL.createObjectURL(f), img = new Image()
    img.onload = () => {
      URL.revokeObjectURL(url)
      const before = pixels.slice()
      const off = h('canvas', { width: W, height: H }), o = off.getContext('2d')
      o.fillStyle = '#fff'
      o.fillRect(0, 0, W, H)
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
      busy = false
      commit(before)
      say(t('photoDone'))
    }
    img.onerror = () => {
      URL.revokeObjectURL(url)
      busy = false
      warn(t('refused'))
    }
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
  }

  // History belongs to the current file only. Do not lose edits to a slow card read.
  async function open(path) {
    if (!discard()) return
    busy = true
    say(t('loading'))
    try {
      await refreshList()
      const next = path ? decode(await bytes(path)) : blank()
      if (!next) return warn(t('refused'))
      const name = path ? path.split('/').pop() : freeName(drawings.map(e => e.name), n => t('drawingN', { n }) + '.bmp')
      file = path ? { name, time: drawings.find(e => e.name === name)?.time ?? 0 } : null
      pixels = next
      undos = []
      redos = []
      nameInput.value = savedName = name.slice(0, -4)
      savedPixels = pixels.slice()
      view.reset()
      paint()
      note = ''
    } catch (e) {
      warn(errorText(e))
    } finally {
      busy = false
      renderUi()
    }
  }

  async function save(copy) {
    if (busy || drawing) return
    busy = true
    say(t('saving'))
    try {
      try { await request('POST', '/api/folder?path=/drawings') } catch (e) { if (e.word !== 'exists') throw e }
      await refreshList()
      // With /drawings/ and .bmp a name of 241 bytes fills a path. A copy gets a word more.
      let base = cleanName(nameInput.value, copy ? 220 : 241) || freeName(drawings.map(e => e.name), n => t('drawingN', { n }) + '.bmp').slice(0, -4)
      if (copy) base = freeName(drawings.map(e => e.name.slice(0, -4)), n => base + ' (' + t('copySuffix') + (n > 1 ? ' ' + n : '') + ')')
      const name = base + '.bmp'
      const same = file && !copy && file.name.toLowerCase() === name.toLowerCase()
      if (!same && drawings.some(e => e.name.toLowerCase() === name.toLowerCase())) return warn(t('drawingTaken'), true)
      const entry = await put('/drawings/' + name, new Blob([encode(pixels)], { type: 'image/bmp' }), same ? file.time : undefined)
      file = { name, time: entry.time }
      nameInput.value = savedName = base
      savedPixels = pixels.slice()
      await refreshList()
      note = t('savedAt', { path: '/drawings/' + name })
      cardChanged('/drawings')
    } catch (e) {
      if (e.word === 'changed') warn(t('drawingChanged', { time: when(e.body.time, localNow()) }), true)
      else warn(errorText(e))
    } finally {
      busy = false
      renderUi()
    }
  }

  function exportFile(png) {
    const name = cleanName(nameInput.value) || t('drawingN', { n: 1 })
    if (png) canvas.toBlob(blob => { if (blob) download(blob, name + '.png') }, 'image/png')
    else download(new Blob([encode(pixels)], { type: 'image/bmp' }), name + '.bmp')
  }

  // --- The window ---
  const toolbar = h('div', { class: 'paint-tools', role: 'group', 'aria-label': t('tools') })
  for (const [id, d] of TOOLS) {
    const b = button(id, d, () => selectTool(id))
    b.classList.add('tool')
    toolButtons[id] = b
    toolbar.append(b)
  }
  const swap = button('paintSwap', 'M4 8h16l-4-4M20 16H4l4 4', () => {
    const old = colour
    colour = secondary
    secondary = old
    say('')
  })
  const palette = h('div', { class: 'swatches', role: 'group', 'aria-label': t('colour') })
  for (const i of [0, 15, 14, 1, 2, 3, 4, 13, 9, 8, 7, 10, 11, 5, 6, 12]) {
    const name = t('colours')[i]
    const s = h('button', { type: 'button', class: 'swatch', style: { backgroundColor: hex(PALETTE[i]) },
      'aria-label': name, title: name + ' · ' + hex(PALETTE[i]), onClick: () => choose(i, false),
      onContextmenu: e => { e.preventDefault(); choose(i, true) } })
    swatches[i] = s
    palette.append(s)
  }
  const choices = h('div', { class: 'segmented', role: 'group', 'aria-label': t('size') })
  for (const n of SIZES) {
    sizeButtons[n] = h('button', { type: 'button', onClick: () => {
      if (tool === 'pencil') pencilSize = n
      else sz = n
      say('')
    } }, h('i', { style: { width: Math.max(n * 1.6, 3) + 'px' } }), n + ' px')
    choices.append(sizeButtons[n])
  }
  const sizes = h('div', { class: 'paint-sizes' }, h('span', { text: t('size') }), choices)
  const solidButton = hint(h('button', { type: 'button', onClick: () => {
    solid = !solid
    say('')
  } }, h('i'), t('paintSolid')), 'paintSolid', 'paint')
  const mode = h('div', { class: 'paint-mode' }, solidButton)
  const colours = h('div', { class: 'paint-colours' },
    h('div', { class: 'paint-ink' }, h('span', { class: 'paint-pair' }, back, front),
      h('div', { class: 'paint-colour-name' }, colourName, colourHex), swap), palette)

  const action = (id, path, onClick) => h('button', { type: 'button', class: 'paint-action', title: t(id),
    'aria-label': t(id), onClick }, icon(path), h('span', { text: t(id) }))
  const newButton = hint(action('newDrawing', 'M8 2v12M2 8h12', () => open()), 'newDrawing', 'paint')
  const importButton = action('photo', 'M2 2h12v12H2zM2 12l4-5 4 5 2-2 2 2M11 5h.2', () => photo.click())
  const openButton = h('label', { class: 'paint-action paint-open', title: t('openDrawing') },
    icon('M1.5 4V3h5l1.5 2h6.5v8H1.5zM2 7h12'), h('span', { text: t('menuOpen') }), openSelect)
  const saveButton = hint(h('button', { type: 'button', 'aria-label': t('saveDevice'), onClick: () => save(false) },
    icon('M2 2h9l3 3v9H2zM5 2v4h5V2M5 14V9h6v5'), h('span', { text: t('save') })), 'saveDevice', 'paint')
  const more = h('button', { type: 'button', title: t('paintMore'), 'aria-label': t('paintMore'), 'aria-haspopup': 'menu',
    onClick: e => {
      const item = (id, run) => ({ text: t(id), run, key: id, scope: 'paint' })
      menu(e, [
        ...(!newButton.offsetWidth ? [item('newDrawing', () => open()), item('photo', () => photo.click()), null] : []),
        item('saveCopy', () => save(true)),
        { text: t('paintPNG'), icon: icon(PATHS.download), run: () => exportFile(true) },
        { text: t('paintBMP'), icon: icon(PATHS.download), run: () => exportFile(false) }, null,
        { text: t('paintClear'), icon: icon(PATHS.trash), run: clear },
      ])
    } }, icon('M4 6l4 4 4-4'))

  body.classList.add('paint-pane')
  const top = h('div', { class: 'paint-top' }, undoButton, redoButton,
    h('label', { class: 'paint-title' }, changed, nameInput), h('span', { class: 'grow' }),
    newButton, openButton, importButton, photo, h('div', { class: 'paint-save' }, saveButton, more))
  body.append(top, h('div', { class: 'paint-main' }, toolbar, view.stage,
      h('div', { class: 'paint-side' }, colours, h('div', { class: 'paint-options' }, sizes, mode), view.overview, tip)), alert,
    h('div', { class: 'paint-bottom' }, h('span', { class: 'paint-resolution', text: W + ' × ' + H + ' px' }),
      view.coords, status, view.controls))
  frame({ bar: top })

  function resize(step) {
    const n = SIZES[SIZES.indexOf(size()) + step]
    if (n && !sizes.hidden) sizeButtons[n].click()
  }
  const commands = { ...view.commands, newDrawing: () => open(), saveDevice: () => save(false), saveCopy: () => save(true),
    undo, redo, keySmaller: () => resize(-1), keyLarger: () => resize(1), paintSwap: () => swap.click(),
    paintSolid: () => { if (canFill()) solidButton.click() } }
  for (const [id] of TOOLS) commands[id] = () => selectTool(id)
  paint()
  open(first)
  return {
    open, dirty, get commands() { return drawing || busy ? null : commands },
    active(on) { if (!on) view.cancel() },
    dispose: view.dispose,
  }
}
