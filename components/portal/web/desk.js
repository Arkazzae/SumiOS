// The desktop: the top bar, the clock and widgets, the dock and the windows.
import { list, post, text, bytes } from './api.js'
import { decode, PALETTE, W as BW, H as BH } from './bmp.js'
import { device, localNow, onCardChange, onStatus, startStatus, stopStatus } from './device.js'
import { batteryIcon, h, icon, PATHS, wifiIcon } from './dom.js'
import { clock, longDate, t, when, zoneName } from './i18n.js'
import { draw, watch } from './live.js'
import { makeDev } from './win-dev.js'
import { makeFiles } from './win-files.js'
import { makeNotes, notePreview } from './win-notes.js'
import { makePaint } from './win-paint.js'
import { makeStore } from './win-store.js'
import { makeSettings } from './win-settings.js'
import { makeScreen } from './win-screen.js'

// Sizes from the design: width, height of the content, and the least of each.
const APPS = [
  { id: 'screen', make: makeScreen, w: 520, h: 360, minW: 360, minH: 260 },
  { id: 'files', make: makeFiles, w: 640, h: 420, minW: 460, minH: 240 },
  { id: 'notes', make: makeNotes, w: 600, h: 420, minW: 420, minH: 240 },
  { id: 'paint', make: makePaint, w: 900, h: 480, minW: 760, minH: 400 },
  { id: 'store', make: makeStore, w: 920, h: 560, minW: 330, minH: 310 },
  { id: 'settings', make: makeSettings, w: 490, h: 492, minW: 348, minH: 310 },
  { id: 'dev', make: makeDev, w: 680, h: 500, minW: 480, minH: 300, apart: true },
]
const START = { store: [0, 0], settings: [0, 0], screen: [800, 120], files: [400, 60], notes: [760, 36], paint: [300, 30], dev: [520, 44] }
const BAR = 46

let current = null

export function hideDesk() {
  current?.dispose()
  current = null
}

export function showDesk(root, loggedOut) {
  hideDesk()
  const stops = []
  const wins = {}
  let top = 10

  // --- The top bar ---

  const activeName = h('span', { class: 'tb-name' })
  const pill = h('div', { class: 'pill', role: 'group' })
  const fullButton = h('button', { type: 'button', class: 'tbb', onClick: toggleFull })
  const desk = h('div', { class: 'desk wallpaper' })

  function renderPill(s) {
    if (!s) return pill.replaceChildren()
    const parts = []
    if (s.usb === true) parts.push(h('span', { class: 'pill-part', text: 'USB' }))
    const wifiLabel = s.wifi ? t('wifi', { name: s.wifi.name }) : t('noWifi')
    if (s.wifi) parts.push(h('span', { class: 'pill-part', title: wifiLabel }, wifiIcon(s.wifi.bars), h('span', { class: 'sr', text: wifiLabel })))
    if (s.battery) {
      const label = t(s.battery.charging ? 'charging' : 'battery', { n: s.battery.percent })
      parts.push(h('span', { class: 'pill-part', title: label }, batteryIcon(s.battery.percent),
        h('span', { 'aria-hidden': 'true', text: `${s.battery.percent}%` }), h('span', { class: 'sr', text: label })))
    }
    parts.push(h('span', { class: 'pill-time', text: clock(localNow()) }))
    pill.replaceChildren(...parts)
  }

  function renderFull() {
    const on = !!document.fullscreenElement
    desk.classList.toggle('full', on)
    fullButton.replaceChildren(icon(on ? PATHS.fullOff : PATHS.fullOn))
    fullButton.setAttribute('aria-label', t(on ? 'fullOff' : 'full'))
    fullButton.title = t(on ? 'fullOff' : 'full')
  }
  function toggleFull() {
    if (document.fullscreenElement) document.exitFullscreen().catch(() => {})
    else desk.requestFullscreen?.().catch(() => {})
  }
  document.addEventListener('fullscreenchange', renderFull)
  stops.push(() => document.removeEventListener('fullscreenchange', renderFull))
  renderFull()
  if (!document.fullscreenEnabled) fullButton.hidden = true

  const logoutButton = h('button', { type: 'button', class: 'tbb', 'aria-label': t('logout'), title: t('logout'),
    onClick: async () => {
      try { await post('/api/logout') } catch {}
      loggedOut()
    } }, icon(PATHS.logout))

  const bar = h('header', { class: 'tb' },
    h('div', { class: 'tb-left' }, h('img', { src: '/wordmark.svg', alt: 'SumiOS', width: 58, height: 13 }), activeName),
    h('div', { class: 'tb-right' }, pill, fullButton, logoutButton))

  // --- The clock and widgets ---

  const dateLine = h('div', { class: 'date' })
  const time = h('div', { class: 'clock' })
  const zone = h('div', { class: 'quiet small' })
  function renderClock() {
    const now = localNow()
    dateLine.textContent = longDate(now)
    time.textContent = clock(now)
    zone.textContent = device.status ? t('deviceTime', { zone: zoneName(device.status.zone) }) : ''
    renderPill(device.status)
  }
  const clockTimer = setInterval(renderClock, 1000)
  stops.push(() => clearInterval(clockTimer))

  // The live thumbnail.
  const thumb = h('canvas', { width: 240, height: 135, class: 'thumb', role: 'img', 'aria-label': t('liveAlt') })
  const liveState = h('span', { class: 'live-state' })
  const liveApp = h('span', { class: 'quiet' })
  const screenTile = h('button', { type: 'button', class: 'tw tile-screen', 'aria-label': t('open', { name: t('screen') }),
    onClick: () => openApp('screen') },
  h('span', { class: 'tile-head' }, liveApp, liveState), thumb)
  stops.push(watch(l => {
    liveState.textContent = { live: t('live'), connecting: t('connecting'), busy: t('busy'), off: t('offlineShort') }[l.state]
    liveState.dataset.state = l.state
    if (l.frames) draw(thumb)
  }))
  const renderApp = s => { liveApp.textContent = s?.app ? `Cardputer · ${s.app.name}` : 'Cardputer' }

  // The newest note and drawing, when there are any.
  const noteTile = h('button', { type: 'button', class: 'tw tile-note', hidden: true })
  const paintTile = h('button', { type: 'button', class: 'tw tile-paint', hidden: true })
  async function newest(folder, ending) {
    try {
      const r = await list(folder)
      return r.entries.filter(e => !e.dir && e.name.toLowerCase().endsWith(ending)).sort((a, b) => b.time - a.time)[0] ?? null
    } catch {
      return null
    }
  }
  async function renderNote() {
    const e = await newest('/notes', '.txt')
    if (!e) return void (noteTile.hidden = true)
    const title = e.name.slice(0, -4)
    let body = ''
    try { body = await text(`/notes/${e.name}`) } catch {}
    noteTile.replaceChildren(
      h('span', { class: 'tile-head' }, h('span', { text: t('notes') }), h('span', { text: when(e.time, localNow()) })),
      h('span', { class: 'tile-title', text: title }),
      notePreview(body, 3))
    noteTile.setAttribute('aria-label', `${t('open', { name: t('notes') })}: ${title}`)
    noteTile.onclick = () => openApp('notes', `/notes/${e.name}`)
    noteTile.hidden = false
  }
  async function renderPaint() {
    const e = await newest('/drawings', '.bmp')
    let pixels = null
    if (e) try { pixels = decode(await bytes(`/drawings/${e.name}`)) } catch {}
    if (!pixels) return void (paintTile.hidden = true)
    const canvas = h('canvas', { width: BW, height: BH, class: 'thumb' })
    const ctx = canvas.getContext('2d'), img = ctx.createImageData(BW, BH)
    pixels.forEach((p, i) => {
      const c = PALETTE[p]
      img.data.set([c >> 16, c >> 8 & 255, c & 255, 255], i * 4)
    })
    ctx.putImageData(img, 0, 0)
    const name = e.name.slice(0, -4)
    paintTile.replaceChildren(h('span', { class: 'tile-crop' }, canvas),
      h('span', { class: 'tile-foot' }, h('span', { class: 'tile-name', text: name }), h('span', { class: 'quiet', text: when(e.time, localNow()) })))
    paintTile.setAttribute('aria-label', `${t('open', { name: t('paint') })}: ${name}`)
    paintTile.onclick = () => openApp('paint', `/drawings/${e.name}`)
    paintTile.hidden = false
  }
  const widgetTimer = setInterval(() => { renderNote(); renderPaint() }, 30000)
  stops.push(() => clearInterval(widgetTimer))
  stops.push(onCardChange(folder => {
    if (!folder || folder.startsWith('/notes')) renderNote()
    if (!folder || folder.startsWith('/drawings')) renderPaint()
  }))

  const widgets = h('div', { class: 'wgs' },
    h('div', { class: 'clock-block' }, dateLine, time, zone),
    screenTile, noteTile, paintTile)

  // --- Windows ---

  const area = h('div', { class: 'area' })
  const dockItems = {}

  function active() {
    let best = null
    for (const w of Object.values(wins)) if (!w.min && (!best || w.z > best.z)) best = w
    return best
  }

  function render() {
    const a = active()
    activeName.textContent = a ? t(a.app.id) : t('desk')
    document.title = a ? `${t(a.app.id)} · SumiOS` : 'SumiOS'
    for (const app of APPS) {
      const w = wins[app.id], item = dockItems[app.id]
      item.mark.dataset.state = !w ? 'closed' : w.min ? 'min' : 'open'
      item.button.setAttribute('aria-label', !w ? t('open', { name: t(app.id) }) : t(w.min ? 'minState' : 'openState', { name: t(app.id) }))
      item.button.title = t(app.id)
    }
    for (const w of Object.values(wins)) {
      const el = w.el
      el.hidden = w.min
      el.classList.toggle('max', w.max)
      el.classList.toggle('active', w === a)
      el.style.zIndex = w.z
      if (!w.max) Object.assign(el.style, { left: w.x + 'px', top: w.y + 'px', width: w.w + 'px', height: w.h + BAR + 'px' })
      else Object.assign(el.style, { left: '', top: '', width: '', height: '' })
      w.maxButton.replaceChildren(icon(w.max ? PATHS.restore : PATHS.maximize, { size: 12, box: 14, stroke: 1.5 }))
      w.maxButton.setAttribute('aria-label', t(w.max ? 'restoreA' : 'maximizeA', { name: t(w.app.id) }))
      w.maxButton.title = t(w.max ? 'restore' : 'maximize')
      w.inst.active?.(w === a)
    }
  }

  function raise(w) {
    if (w.z === top && !w.min) return
    w.z = ++top
    w.min = false
    render()
  }

  // Keeps a window where its bar can still be reached.
  function fit(w) {
    const r = area.getBoundingClientRect()
    w.w = Math.min(w.w, Math.max(w.app.minW, r.width - 16))
    w.x = Math.max(0, Math.min(w.x, r.width - Math.min(w.w, 120)))
    w.y = Math.max(0, Math.min(w.y, r.height - BAR - 20))
  }

  function openApp(id, arg) {
    const app = APPS.find(a => a.id === id)
    let w = wins[id]
    if (!w) {
      const [x, y] = START[id]
      w = wins[id] = { app, x, y, w: app.w, h: app.h, z: ++top, min: false, max: false }
      if (id === 'settings' || id === 'store') {
        if (id === 'store') w.w = Math.min(w.w, area.clientWidth - 24)
        w.x = Math.max(12, Math.min(430, (area.clientWidth - w.w) * (id === 'store' ? .86 : .65)))
        w.h = Math.max(app.minH, Math.min(w.h, area.clientHeight - BAR - 120))
        w.y = Math.max(10, (area.clientHeight - w.h - BAR - 90) / 2)
      }
      build(w)
      fit(w)
      w.inst = app.make(w.body, { close: () => closeApp(id), openApp }, arg)
    } else if (arg !== undefined) w.inst.open?.(arg)
    raise(w)
    render()
    if (matchMedia('(max-width: 760px)').matches) w.el.scrollIntoView({ block: 'nearest' })
  }

  function closeApp(id) {
    const w = wins[id]
    if (!w) return
    w.inst.dispose?.()
    w.el.remove()
    delete wins[id]
    render()
    dockItems[id].button.focus()
  }

  function build(w) {
    const name = t(w.app.id)
    const button = (cls, label, title, d, onClick) => h('button', { type: 'button', class: `wc ${cls}`, 'aria-label': label, title, onClick },
      d ? icon(d, { size: 12, box: 14, stroke: 1.6 }) : null)
    w.maxButton = button('', '', '', null, () => { w.max = !w.max; raise(w); render() })
    const title = h('span', { class: 'win-title', text: name })
    const barEl = h('div', { class: 'bar' },
      h('img', { src: `/icons/${w.app.id}.svg`, alt: '', width: 22, height: 22 }), title,
      button('', t('minimizeA', { name }), t('minimize'), PATHS.minimize, () => { w.min = true; render() }),
      w.maxButton,
      button('wx', t('closeA', { name }), t('close'), PATHS.close, () => closeApp(w.app.id)))
    w.body = h('div', { class: 'win-body' })
    w.el = h('section', { class: 'win', 'aria-label': name }, h('div', { class: 'wi' }, barEl, w.body))
    w.el.addEventListener('pointerdown', () => raise(w))
    w.el.addEventListener('focusin', () => raise(w))
    barEl.addEventListener('dblclick', e => {
      if (e.target.closest('button')) return
      w.max = !w.max
      render()
    })
    // Dragging by the bar.
    barEl.addEventListener('pointerdown', e => {
      if (w.max || e.button !== 0 || e.target.closest('button')) return
      barEl.setPointerCapture(e.pointerId)
      const sx = e.clientX, sy = e.clientY, ox = w.x, oy = w.y
      const move = m => {
        w.x = ox + m.clientX - sx
        w.y = oy + m.clientY - sy
        fit(w)
        render()
      }
      const up = () => {
        barEl.removeEventListener('pointermove', move)
        barEl.removeEventListener('pointerup', up)
        barEl.removeEventListener('pointercancel', up)
      }
      barEl.addEventListener('pointermove', move)
      barEl.addEventListener('pointerup', up)
      barEl.addEventListener('pointercancel', up)
    })
    // Resizing from every edge and corner.
    for (const dir of ['n', 's', 'e', 'w', 'nw', 'ne', 'sw', 'se']) {
      const handle = h('div', { class: `rz rz-${dir}`, 'aria-hidden': 'true' })
      handle.addEventListener('pointerdown', e => {
        if (w.max) return
        e.stopPropagation()
        handle.setPointerCapture(e.pointerId)
        raise(w)
        const r = { sx: e.clientX, sy: e.clientY, x: w.x, y: w.y, w: w.w, h: w.h }
        const move = m => {
          const dx = m.clientX - r.sx, dy = m.clientY - r.sy
          if (dir.includes('e')) w.w = Math.max(w.app.minW, r.w + dx)
          if (dir.includes('s')) w.h = Math.max(w.app.minH, r.h + dy)
          if (dir.includes('w')) {
            let nw = Math.max(w.app.minW, r.w - dx), nx = r.x + r.w - nw
            if (nx < 0) { nw += nx; nx = 0 }
            w.w = nw
            w.x = nx
          }
          if (dir.includes('n')) {
            let nh = Math.max(w.app.minH, r.h - dy), ny = r.y + r.h - nh
            if (ny < 0) { nh += ny; ny = 0 }
            w.h = nh
            w.y = ny
          }
          render()
        }
        const up = () => {
          handle.removeEventListener('pointermove', move)
          handle.removeEventListener('pointerup', up)
        }
        handle.addEventListener('pointermove', move)
        handle.addEventListener('pointerup', up)
      })
      w.el.append(handle)
    }
    area.append(w.el)
  }

  // --- The dock ---

  const dock = h('nav', { class: 'dock glass', 'aria-label': t('dock') })
  for (const app of APPS) {
    if (app.apart) dock.append(h('span', { class: 'dock-sep', 'aria-hidden': 'true' }))
    const button = h('button', { type: 'button', class: 'dt', onClick: () => {
      const w = wins[app.id]
      // The focused app goes down to the dock; any other comes up.
      if (w && !w.min && w === active()) {
        w.min = true
        render()
      } else openApp(app.id)
    } }, h('img', { src: `/icons/${app.id}.svg`, alt: '', width: 54, height: 54 }))
    const mark = h('span', { class: 'mark', 'aria-hidden': 'true' })
    dockItems[app.id] = { button, mark }
    dock.append(h('div', { class: 'dock-item' }, button, mark))
  }

  area.append(widgets, dock)
  desk.append(bar, area)
  root.replaceChildren(desk)
  render()

  stops.push(onStatus(s => { renderClock(); renderApp(s) }))
  startStatus()
  renderClock()
  renderApp(null)
  renderNote()
  renderPaint()

  current = {
    dispose() {
      for (const w of Object.values(wins)) w.inst.dispose?.()
      for (const s of stops) s()
      stopStatus()
      if (document.fullscreenElement) document.exitFullscreen().catch(() => {})
    },
  }
}
