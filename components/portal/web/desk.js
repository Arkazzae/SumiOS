// The desktop: the top bar, the clock and widgets, the dock and the windows.
import { post } from './api.js'
import { desktopMotion } from './desktop-motion.js'
import { extensions, iconOf } from './extensions.js'
import { device, localNow, refresh, startStatus, stopStatus } from './device.js'
import { dockGestures } from './dock.js'
import { batteryIcon, h, icon, PATHS, wifiIcon } from './dom.js'
import { clock, longDate, t } from './i18n.js'
import { later } from './later.js'
import { makeLauncher } from './launcher.js'
import { makeMenu } from './menu.js'
import { handleShortcut, hint, makeShortcuts } from './shortcuts.js'
import { makeWidgets } from './widgets.js'
import { makeFiles } from './win-files.js'
import { makeNotes } from './win-notes.js'
import { makePaint } from './win-paint.js'
import { makeExtension } from './win-ext.js'
import { makeSettings } from './win-settings.js'
import { makeScreen } from './win-screen.js'

// Sizes from the design: width, height of the content, and the least of each.
const CORE = [
  { id: 'screen', make: makeScreen, w: 732, h: 504, minW: 340, minH: 306 },
  { id: 'files', make: makeFiles, w: 960, h: 524, minW: 340, minH: 310 },
  { id: 'notes', make: makeNotes, w: 900, h: 530, minW: 360, minH: 320 },
  { id: 'paint', make: makePaint, w: 1040, h: 580, minW: 460, minH: 410 },
  { id: 'calendar', make: later(async () => (await import('./win-calendar.js')).makeCalendar, 'win-calendar'), w: 1000, h: 590, minW: 340, minH: 360 },
  { id: 'flashcards', make: later(async () => (await import('./win-flashcards.js')).makeFlashcards, 'win-flashcards'), w: 940, h: 560, minW: 340, minH: 340 },
  { id: 'reader', make: later(async () => (await import('./win-reader.js')).makeReader, 'win-reader'), w: 960, h: 570, minW: 340, minH: 360 },
  { id: 'radio', make: later(async () => (await import('./win-radio.js')).makeRadio, 'win-radio'), w: 860, h: 540, minW: 340, minH: 380 },
  { id: 'music', make: later(async () => (await import('./win-music.js')).makeMusic, 'win-music', 'sounds'), w: 900, h: 560, minW: 340, minH: 380 },
  { id: 'recorder', make: later(async () => (await import('./win-recorder.js')).makeRecorder, 'win-recorder', 'sounds'), w: 700, h: 560, minW: 340, minH: 360 },
  { id: 'sushi', make: later(async () => (await import('./win-sushi.js')).makeSushi, 'win-sushi'), w: 640, h: 440, minW: 340, minH: 320 },
  { id: 'store', make: later(async () => (await import('./win-store.js')).makeStore, 'win-store'), w: 1056, h: 660, minW: 330, minH: 310 },
  { id: 'settings', make: makeSettings, w: 860, h: 540, minW: 348, minH: 348 },
  { id: 'terminal', make: later(async () => (await import('./win-terminal.js')).makeTerminal), w: 704, h: 418, minW: 340, minH: 212, apart: true },
]
// The core windows and the windows the apps brought.
const windows = () => [...CORE,
  ...[...extensions].map(([id, declared]) => ({ id, service: true, w: declared.window[0], h: declared.window[1],
    minW: 326, minH: 322, make: makeExtension(id, declared) }))]
let APPS = windows()
// These always have an icon in the dock. The other windows have one while they are open.
const PINNED = new Set(['screen', 'files', 'notes', 'paint', 'store', 'settings', 'terminal'])
const dockPlace = app => app.apart ? 2 : PINNED.has(app.id) ? 0 : 1
const START = { store: [0, 0], settings: [0, 0], screen: [800, 120], files: [400, 60], notes: [760, 36], paint: [300, 30], terminal: [740, 96] }
const BAR = 46

let current = null

export function hideDesk() {
  current?.dispose()
  current = null
}

export function showDesk(root, loggedOut) {
  hideDesk()
  APPS = windows()
  const stops = []
  const wins = {}
  let top = 10

  // --- The top bar ---

  const system = h('button', { type: 'button', class: 'tb-system' },
    h('img', { src: '/wordmark.svg', alt: 'SumiOS', width: 58, height: 13 }))
  const activeName = h('button', { type: 'button', class: 'tb-name' })
  const pill = h('button', { type: 'button', class: 'pill', 'aria-label': t('statusMenu') })
  let page = 'desk'
  const widgetIcon = 'M2 2h5v5H2zM10 2h4v5h-4zM2 10h5v4H2zM10 10h4v4h-4z'
  const widgetButton = h('button', { type: 'button', class: 'tbb', title: t('widgets'), 'aria-label': t('widgets'),
    'aria-pressed': 'false', onClick: () => showGallery(page !== 'widgets') }, icon(widgetIcon))
  const fullButton = h('button', { type: 'button', class: 'tbb', onClick: toggleFull })
  const desk = h('div', { class: 'desk wallpaper' })

  const { menu, dismiss, bindMenu } = makeMenu(desk)
  const shortcuts = makeShortcuts(desk, (section, search) => openFromKeys('settings', { section, search }))
  const keyIcon = 'M1 3h14v10H1zM4 6h.1M6.6 6h.1M9.3 6h.1M12 6h.1M4 8.3h.1M6.6 8.3h.1M9.3 8.3h.1M12 8.3h.1M5.5 10.6h5'
  function showKeys() {
    dismiss()
    shortcuts.show(page === 'desk' ? active()?.app.id : page === 'launcher' ? 'dock' : 'desk', keyButton)
  }
  const keyButton = hint(h('button', { type: 'button', class: 'tbb', 'aria-label': t('shortcuts'),
    'aria-haspopup': 'dialog', onClick: showKeys }, icon(keyIcon, { stroke: 1.15, size: 18 })), 'shortcuts')
  hint(widgetButton, 'widgets')
  stops.push(dismiss)

  let lastStatus, lastTime
  function renderPill(s) {
    const time = clock(localNow())
    if (s === lastStatus && time === lastTime) return
    lastStatus = s
    lastTime = time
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
    parts.push(h('span', { class: 'pill-time', text: time }))
    pill.replaceChildren(...parts)
  }

  function renderFull() {
    const on = !!document.fullscreenElement
    desk.classList.toggle('full', on)
    fullButton.replaceChildren(icon(on ? PATHS.fullOff : PATHS.fullOn))
    fullButton.setAttribute('aria-label', t(on ? 'fullOff' : 'full'))
    hint(fullButton, 'full', 'desk', t(on ? 'fullOff' : 'full'))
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
    h('div', { class: 'tb-left' }, system, activeName),
    h('div', { class: 'tb-right' }, pill, keyButton, widgetButton, fullButton, logoutButton))

  const widgets = makeWidgets({ openApp, menu, showGallery, renderPill })
  const launcher = makeLauncher({ apps: APPS, openApp, menu, close: () => showPage('desk') })
  stops.push(widgets.dispose, launcher.dispose)

  function showGallery(on) { showPage(on ? 'widgets' : 'desk') }
  function showPage(next) {
    if (next === page) return
    dismiss()
    const previous = page
    page = next
    widgetButton.setAttribute('aria-pressed', String(page === 'widgets'))
    desk.classList.toggle('editing', page === 'widgets')
    desk.classList.toggle('launching', page === 'launcher')
    dock.hidden = page !== 'desk'
    widgets.grid.hidden = page === 'launcher'
    gestures.reset()
    render('page')
    widgets.edit(page === 'widgets')
    launcher.show(page === 'launcher')
    if (page === 'desk') {
      if (active()) focusWindow(active())
      else (previous === 'launcher' ? launchButton : widgetButton).focus({ preventScroll: true })
    }
    area.scrollTop = 0
    bar.scrollIntoView({ block: 'start' })
  }
  function escapePage(e) {
    if (page !== 'desk' && e.key === 'Escape' && !e.defaultPrevented) {
      e.preventDefault()
      showPage('desk')
    }
  }
  document.addEventListener('keydown', escapePage)
  stops.push(() => document.removeEventListener('keydown', escapePage))

  // --- Windows ---

  const area = h('div', { class: 'area' })
  const dockItems = {}

  function active() {
    let best = null
    for (const w of Object.values(wins)) if (!w.min && (!best || w.z > best.z)) best = w
    return best
  }

  function layout(w) {
    const style = w.el.style
    w.el.classList.toggle('max', w.slot === 'max')
    w.el.dataset.slot = w.slot
    if (!w.slot) Object.assign(style, { left: w.x + 'px', top: w.y + 'px', width: w.w + 'px', height: w.h + BAR + 'px' })
    else Object.assign(style, { left: '', top: '', width: '', height: '' })
  }

  function render(why) {
    const a = page === 'desk' ? active() : null
    activeName.textContent = t(a ? a.app.id : page)
    activeName.setAttribute('aria-label', t('appActions', { name: activeName.textContent }))
    document.title = page !== 'desk' || a ? `${activeName.textContent} · SumiOS` : 'SumiOS'
    let shown = 1 // The launcher.
    for (const app of APPS) {
      const w = wins[app.id], item = dockItems[app.id]
      item.slot.hidden = !w && !PINNED.has(app.id)
      if (!item.slot.hidden) shown++
      item.mark.dataset.state = !w ? 'closed' : w.min ? 'min' : 'open'
      item.button.setAttribute('aria-label', !w ? t('open', { name: t(app.id) }) : t(w.min ? 'minState' : 'openState', { name: t(app.id) }))
    }
    dock.style.setProperty('--icons', shown)
    dock.classList.toggle('many', shown > 8)
    for (const w of Object.values(wins)) {
      const el = w.el
      const visible = page === 'desk' && !w.min
      el.classList.toggle('active', w === a)
      el.style.zIndex = w.z
      layout(w)
      motion.show(w, visible, dockItems[w.app.id].button, why)
      w.maxButton.replaceChildren(icon(w.slot ? PATHS.restore : PATHS.maximize, { size: 12, box: 14, stroke: 1.5 }))
      w.maxButton.setAttribute('aria-label', t(w.slot ? 'restoreA' : 'maximizeA', { name: t(w.app.id) }))
      hint(w.maxButton, 'keyMax', 'desk', t(w.slot ? 'restore' : 'maximize'))
      w.inst.active?.(w === a, visible)
    }
  }

  function raise(w) {
    desktopWindows = []
    if (w.z === top && !w.min) return
    w.z = ++top
    w.min = false
    render()
  }

  function minimize(w) {
    desktopWindows = []
    w.min = true
    render()
    if (active()) focusWindow(active())
    else dockItems[w.app.id].button.focus({ preventScroll: true })
  }

  const wide = matchMedia('(min-width: 761px)')
  const canTile = w => wide.matches && area.clientWidth >= w.app.minW * 2 + 36
  function align(w, slot) {
    raise(w)
    motion.reframe(w.el, () => {
      w.slot = slot
      render()
    })
    focusWindow(w)
  }
  const maximize = w => align(w, w.slot ? '' : 'max')
  function arrangement(w) {
    const items = [{ text: t(w.slot ? 'restore' : 'maximize'), key: 'keyMax', run: () => maximize(w) }]
    if (canTile(w)) {
      for (const [slot, key] of [['left', 'keyLeftHalf'], ['right', 'keyRightHalf']])
        if (w.slot !== slot) items.push({ text: t(key), key, run: () => align(w, slot) })
    }
    return items
  }

  // Restoring the desktop brings back only the windows that were visible.
  let desktopWindows = []
  function toggleDesktop() {
    showPage('desk')
    if (active()) {
      desktopWindows = Object.values(wins).filter(w => !w.min)
      for (const w of desktopWindows) w.min = true
    } else {
      for (const w of desktopWindows) w.min = false
      desktopWindows = []
    }
    render('desktop')
    focusWindow(active())
  }

  function focusWindow(w) {
    if (!w) return launchButton.focus()
    if (!w.el.contains(document.activeElement)) {
      const last = w.last?.isConnected && w.last.getClientRects().length ? w.last : null
      ;(last || w.el).focus({ preventScroll: true })
    }
    if (matchMedia('(max-width: 760px)').matches) w.el.scrollIntoView({ block: 'nearest' })
  }

  function cycle(step) {
    const open = Object.values(wins)
    if (!open.length) return
    const i = open.indexOf(active())
    const w = open[i < 0 ? 0 : (i + step + open.length) % open.length]
    raise(w)
    focusWindow(w)
  }

  function appMenu(e, id) {
    const w = wins[id]
    const items = []
    if (!w || w.min || w !== active())
      items.push({ text: t(w?.min ? 'menuRestore' : 'menuOpen'), run: () => openApp(id) })
    if (id === 'settings') items.push({ text: t('dev'), key: 'dev', run: () => openApp('settings', 'dev') })
    if (w) {
      if (!w.min) items.push({ text: t('minimize'), key: 'minimize', run: () => minimize(w) })
      if (wide.matches) items.push(...arrangement(w))
      items.push(null, { text: t('close'), key: 'close', run: () => closeApp(id) })
    }
    if (e.target.closest('.dock')) items.push(...resetDock())
    menu(e, items)
  }

  // Keep enough of the title bar in reach when dragging.
  function fit(w, r = area.getBoundingClientRect()) {
    w.w = Math.min(w.w, Math.max(w.app.minW, r.width - 16))
    w.x = Math.max(0, Math.min(w.x, r.width - Math.min(w.w, 120)))
    w.y = Math.max(0, Math.min(w.y, r.height - BAR - 20))
  }

  // Use one preview for all title bars. The window retains its free position
  // while tiled, so a double click or pulling it off the edge restores its size.
  const preview = h('div', { class: 'snap-preview', hidden: true, 'aria-hidden': 'true' })
  let cancelDrag
  function drag(e, w, barEl) {
    if (!wide.matches || e.button !== 0 || !e.isPrimary || e.target.closest('button')) return
    motion.settle(w.el)
    const areaBox = area.getBoundingClientRect(), box = w.el.getBoundingClientRect()
    const original = { x: w.x, y: w.y, slot: w.slot }
    const offsetX = (e.clientX - box.left) * w.w / box.width
    const offsetY = e.clientY - box.top
    const listeners = new AbortController()
    const options = { signal: listeners.signal }
    let moved = false, edge = ''
    barEl.setPointerCapture(e.pointerId)
    barEl.addEventListener('pointermove', m => {
      if (m.pointerId !== e.pointerId || (!moved && Math.hypot(m.clientX - e.clientX, m.clientY - e.clientY) < 4)) return
      moved = true
      w.slot = ''
      w.x = Math.round(m.clientX - areaBox.left - offsetX)
      w.y = Math.round(m.clientY - areaBox.top - offsetY)
      fit(w, areaBox)
      const tile = areaBox.width >= w.app.minW * 2 + 36
      const target = m.clientY <= areaBox.top + 6 ? 'max'
        : tile && m.clientX <= areaBox.left + 12 ? 'left'
        : tile && m.clientX >= areaBox.right - 12 ? 'right' : ''
      if (target !== edge) {
        edge = target
        preview.dataset.slot = edge
        preview.style.zIndex = w.z - 1
        preview.hidden = !edge
      }
      layout(w)
    }, options)
    function finish(cancel) {
      listeners.abort()
      cancelDrag = null
      preview.hidden = true
      if (barEl.hasPointerCapture(e.pointerId)) barEl.releasePointerCapture(e.pointerId)
      if (!moved) return
      if (cancel || edge) {
        w.x = original.x
        w.y = original.y
        align(w, cancel ? original.slot : edge)
      } else render()
    }
    cancelDrag = () => finish(true)
    barEl.addEventListener('pointerup', up => { if (up.pointerId === e.pointerId) finish(false) }, options)
    barEl.addEventListener('lostpointercapture', cancelDrag, options)
    window.addEventListener('blur', cancelDrag, options)
    window.addEventListener('keydown', key => {
      if (key.key !== 'Escape') return
      key.preventDefault()
      key.stopPropagation()
      finish(true)
    }, { capture: true, signal: listeners.signal })
  }
  stops.push(() => cancelDrag?.())

  function resizeDesktop() {
    cancelDrag?.()
    if (!wide.matches) return
    const r = area.getBoundingClientRect()
    for (const w of Object.values(wins)) {
      if (w.slot && w.slot !== 'max' && !canTile(w)) w.slot = ''
      fit(w, r)
      w.x = Math.min(w.x, Math.max(0, r.width - w.w - 8))
      w.y = Math.min(w.y, Math.max(0, r.height - w.h - BAR - 100))
    }
    render()
  }
  window.addEventListener('resize', resizeDesktop)
  stops.push(() => window.removeEventListener('resize', resizeDesktop))

  function openApp(id, arg) {
    const app = APPS.find(a => a.id === id)
    let w = wins[id]
    if (!w) {
      const [x, y] = START[id] ?? [0, 0]
      w = wins[id] = { app, x, y, w: app.w, h: app.h, z: ++top, min: false, slot: '' }
      if (id !== 'terminal') {
        w.w = Math.min(w.w, area.clientWidth - 24)
        w.x = Math.max(12, Math.min(430, (area.clientWidth - w.w) * (id === 'store' ? .86 : .65)))
        w.h = Math.max(app.minH, Math.min(w.h, area.clientHeight - BAR - 120))
        w.y = Math.max(10, (area.clientHeight - w.h - BAR - 90) / 2)
      }
      build(w)
      fit(w)
      w.x = Math.max(0, Math.min(w.x, area.clientWidth - w.w - 8))
      // On a tall desktop, place Terminal below the widgets if it won't fit beside them.
      if (id === 'terminal' && w.x < x && area.clientWidth > 760) {
        const below = Math.max(...Array.from(widgets.grid.children, tile => tile.offsetTop + tile.offsetHeight)) + 24
        if (below + w.h + BAR < dock.offsetTop) { w.x = Math.min(40, w.x); w.y = below }
      }
      w.inst = app.make(w.body, { close: () => closeApp(id), openApp, menu }, arg)
    } else if (arg !== undefined) w.inst.open?.(arg)
    raise(w)
    render()
    if (matchMedia('(max-width: 760px)').matches) w.el.scrollIntoView({ block: 'nearest' })
  }

  function closeApp(id) {
    const w = wins[id]
    if (!w) return
    if (w.inst.dirty?.() && !window.confirm(t('keyDiscard'))) return
    cancelDrag?.()
    desktopWindows = desktopWindows.filter(other => other !== w)
    w.inst.dispose?.()
    motion.settle(w.el)
    w.el.remove()
    delete wins[id]
    render()
    const { slot, button } = dockItems[id]
    if (active()) focusWindow(active())
    else (slot.hidden ? launchButton : button).focus({ preventScroll: true })
  }

  function build(w) {
    const name = t(w.app.id)
    const button = (cls, label, title, d, onClick) => h('button', { type: 'button', class: `wc ${cls}`, 'aria-label': label, title, onClick },
      d ? icon(d, { size: 12, box: 14, stroke: 1.6 }) : null)
    w.maxButton = button('', '', '', null, () => maximize(w))
    const title = h('span', { class: 'win-title', text: name })
    const barEl = h('div', { class: 'bar', onContextmenu: e => appMenu(e, w.app.id) },
      h('img', { src: iconOf(w.app.id), alt: '', draggable: 'false', width: 22, height: 22 }), title,
      hint(button('', t('minimizeA', { name }), t('minimize'), PATHS.minimize, () => minimize(w)), 'minimize'),
      w.maxButton,
      hint(button('wx', t('closeA', { name }), t('close'), PATHS.close, () => closeApp(w.app.id)), 'close'))
    w.body = h('div', { class: 'win-body' })
    w.el = h('section', { class: 'win', tabindex: -1, 'aria-label': name }, h('div', { class: 'wi' }, barEl, w.body))
    w.el.addEventListener('pointerdown', () => raise(w))
    w.el.addEventListener('focusin', e => {
      if (w.body.contains(e.target)) w.last = e.target
      raise(w)
    })
    barEl.addEventListener('dblclick', e => {
      if (e.target.closest('button')) return
      maximize(w)
    })
    barEl.addEventListener('pointerdown', e => drag(e, w, barEl))
    // Resizing from every edge and corner.
    for (const dir of ['n', 's', 'e', 'w', 'nw', 'ne', 'sw', 'se']) {
      const handle = h('div', { class: `rz rz-${dir}`, 'aria-hidden': 'true' })
      handle.addEventListener('pointerdown', e => {
        if (w.slot || e.button !== 0) return
        motion.settle(w.el)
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
          layout(w)
        }
        const up = () => {
          handle.removeEventListener('pointermove', move)
          handle.removeEventListener('pointerup', up)
          handle.removeEventListener('lostpointercapture', up)
        }
        handle.addEventListener('pointermove', move)
        handle.addEventListener('pointerup', up)
        handle.addEventListener('lostpointercapture', up)
      })
      w.el.append(handle)
    }
    area.append(w.el)
  }

  // --- The dock ---

  const dock = h('nav', { class: 'dock', 'aria-label': t('dock') })
  const resetDock = () => gestures.changed ? [null, { text: t('restoreDock'), run: gestures.restore }] : []
  const showLauncher = () => showPage('launcher')
  const launchButton = h('button', { type: 'button', class: 'dt', 'aria-label': t('launcher'),
    onClick: showLauncher, onContextmenu: e => menu(e, [
      { text: t('launcher'), run: showLauncher }, { text: t('store'), run: () => openApp('store') }, ...resetDock(),
    ]) }, h('img', { src: '/icons/launcher.svg', alt: '', draggable: 'false', width: 54, height: 54 }))
  dock.append(h('div', { class: 'dock-item' }, hint(launchButton, 'launcher', 'dock')))
  for (const app of [...APPS].sort((a, b) => dockPlace(a) - dockPlace(b))) {
    if (app.apart) dock.append(h('span', { class: 'dock-sep', 'aria-hidden': 'true' }))
    const button = h('button', { type: 'button', class: 'dt', onContextmenu: e => appMenu(e, app.id), onClick: () => {
      const w = wins[app.id]
      // The focused app goes down to the dock; any other comes up.
      if (w && !w.min && w === active()) minimize(w)
      else openFromKeys(app.id)
    } }, h('img', { loading: PINNED.has(app.id) ? null : 'lazy', src: iconOf(app.id), alt: '', draggable: 'false', width: 54, height: 54 }))
    const mark = h('span', { class: 'mark', 'aria-hidden': 'true' })
    const slot = h('div', { class: 'dock-item', hidden: !PINNED.has(app.id) }, button, mark)
    dockItems[app.id] = { slot, button, mark }
    hint(button, app.id, 'dock')
    dock.append(slot)
  }
  const motion = desktopMotion(dock), gestures = dockGestures(dock)
  stops.push(motion.dispose, gestures.dispose)
  dock.addEventListener('keydown', e => {
    if (e.altKey || e.ctrlKey || e.metaKey || e.shiftKey) return
    const buttons = [...dock.querySelectorAll('.dock-item:not([hidden]) button')]
    const i = buttons.indexOf(e.target)
    const next = { ArrowRight: i + 1, ArrowLeft: i - 1, Home: 0, End: buttons.length - 1 }[e.key]
    if (i < 0 || next === undefined) return
    e.preventDefault()
    buttons[(next + buttons.length) % buttons.length].focus()
  })

  const reload = () => { refresh(); widgets.refresh() }
  function openFromKeys(id, arg) {
    showPage('desk')
    openApp(id, arg)
    focusWindow(wins[id])
  }

  const launch = id => ({ text: t(id), key: id, run: () => id === 'launcher' ? showLauncher() : openFromKeys(id),
    icon: h('img', { src: iconOf(id), width: 18, height: 18, alt: '' }) })
  const symbol = path => icon(path, { size: 18, stroke: 1.35 })
  const desktopAction = () => ({ text: t(active() ? 'showDesktop' : 'keyRestore'), key: 'keyDesktop',
    icon: symbol('M2 3h12v8H2zM8 11v2M5.5 13h5'), run: toggleDesktop })
  bindMenu(system, () => {
    const items = [launch('settings'), launch('launcher'),
      { text: t('widgets'), key: 'widgets', icon: symbol(widgetIcon), run: () => showGallery(true) },
      { text: t('shortcuts'), key: 'shortcuts', icon: symbol(keyIcon), run: showKeys }]
    if (active() || desktopWindows.length) items.push(null, desktopAction())
    items.push(...resetDock(), null, { text: t('logout'), icon: symbol(PATHS.logout), run: () => logoutButton.click() })
    return items
  })
  // Use the focused app's own commands, including the user's key bindings.
  const quick = {
    files: ['newFolder', 'upload', 'keyFind', 'prefsReload'],
    notes: ['newNote', 'save', 'saveCopy', 'noteSearch'],
    paint: ['newDrawing', 'saveDevice', 'saveCopy', 'undo', 'redo'],
    calendar: ['calNew', 'calToday', 'prefsReload'],
    flashcards: ['cardsNew', 'save', 'saveCopy', 'prefsReload'],
    reader: ['bookAdd', 'bookSearch', 'prefsReload'],
    radio: ['radioAdd', 'save', 'undo', 'radioUp', 'radioDown'],
    music: ['musicNew', 'upload', 'prefsReload'], recorder: ['prefsReload'], sushi: ['sushiSend'],
    settings: ['prefsSearch'], store: ['shopSearch', 'shopRefresh'],
    screen: ['screenPause', 'screenPad', 'shot'],
  }
  bindMenu(activeName, () => {
    if (page !== 'desk') return [{ text: t('desk'), run: () => showPage('desk') }]
    const w = active()
    if (!w) return [launch('files'), launch('terminal'), launch('launcher'), null,
      ...Object.keys(wins).filter(id => id !== 'files' && id !== 'terminal').map(launch),
      ...(desktopWindows.length ? [desktopAction()] : []),
      { text: t('prefsReload'), key: 'prefsReload', run: reload }]
    const scope = w.app.id, items = []
    for (const key of quick[scope] || []) {
      if (w.inst.commands?.[key]) items.push({ text: t(key), key, scope, run() {
        focusWindow(w)
        w.inst.commands?.[key]?.()
      } })
    }
    if (items.length) items.push(null)
    if (wide.matches) items.push(...arrangement(w))
    items.push({ text: t('minimize'), key: 'minimize', run: () => minimize(w) },
      { text: t('close'), key: 'close', run: () => closeApp(scope) }, null, desktopAction())
    const others = Object.values(wins).filter(other => other !== w).sort((a, b) => b.z - a.z)
    if (others.length) items.push(null, ...others.map(other => launch(other.app.id)))
    return items
  })
  bindMenu(pill, () => {
    const s = device.status
    const tab = panel => () => openFromKeys('settings', { panel })
    const items = [{ text: longDate(localNow()) + ' · ' + clock(localNow()), run: tab(1) }]
    if (s?.battery) items.push({ text: t(s.battery.charging ? 'charging' : 'battery', { n: s.battery.percent }),
      icon: batteryIcon(s.battery.percent), run: tab(0) })
    items.push({ text: s?.wifi ? t('wifi', { name: s.wifi.name }) : t('noWifi'), icon: wifiIcon(s?.wifi?.bars ?? 0), run: tab(2) })
    if (s?.app) items.push({ ...launch('screen'), text: t('screen') + ' · ' + s.app.name })
    items.push(null, launch('settings'), { text: t('prefsReload'), run: refresh })
    return items
  })

  // The press that dismisses a menu must not also hide the windows beneath it.
  let wallpaperPress = false
  function rememberPress(e) {
    wallpaperPress = e.button === 0 && !desk.querySelector('[role=menu]') && page === 'desk' &&
      wide.matches && (e.target === area || e.target === widgets.grid)
  }
  document.addEventListener('pointerdown', rememberPress, true)
  stops.push(() => document.removeEventListener('pointerdown', rememberPress, true))
  area.addEventListener('click', e => {
    if (wallpaperPress && (e.target === area || e.target === widgets.grid) && (active() || desktopWindows.length))
      toggleDesktop()
    wallpaperPress = false
  })

  function keydown(e) {
    if (shortcuts.open) return
    const w = page === 'desk' ? active() : null
    if (page === 'desk' && !w && desktopWindows.length && e.key === 'Escape' && !e.defaultPrevented) {
      e.preventDefault()
      return toggleDesktop()
    }
    const actions = {
      shortcuts: showKeys, launcher: () => showPage(page === 'launcher' ? 'desk' : 'launcher'),
      widgets: () => showGallery(page !== 'widgets'), keyDesktop: toggleDesktop,
      dev: () => openFromKeys('settings', 'dev'),
    }
    if (document.fullscreenEnabled) actions.full = toggleFull
    for (const app of APPS) actions[app.id] = () => openFromKeys(app.id)
    if (page === 'desk') {
      actions.keyCycle = () => cycle(1)
      actions.keyReverse = () => cycle(-1)
      if (!w) actions.prefsReload = reload
      if (w) {
        actions.minimize = () => { minimize(w); focusWindow(active()) }
        actions.close = () => { closeApp(w.app.id); focusWindow(active()) }
        if (wide.matches) actions.keyMax = () => maximize(w)
        if (canTile(w)) {
          actions.keyLeftHalf = () => align(w, 'left')
          actions.keyRightHalf = () => align(w, 'right')
        }
      }
    }
    handleShortcut(e, w?.app.id, w?.inst.commands, actions)
  }
  document.addEventListener('keydown', keydown)
  stops.push(() => document.removeEventListener('keydown', keydown))

  area.addEventListener('contextmenu', e => {
    if (page !== 'desk' || e.defaultPrevented || e.target.closest('.win, .dock, .tw')) return
    const items = [launch('files'), launch('terminal'), null,
      launch('launcher'),
      { text: t('widgets'), key: 'widgets', icon: symbol(widgetIcon), run: () => showGallery(true) },
      { text: t('prefsReload'), key: !active() && 'prefsReload', icon: symbol('M13 2v4H9M13 6a5.4 5.4 0 1 0 .1 3.8'), run: reload }]
    if (active() || desktopWindows.length) items.push(desktopAction())
    if (document.fullscreenEnabled)
      items.push({ text: t(document.fullscreenElement ? 'fullOff' : 'full'), key: 'full',
        icon: symbol(document.fullscreenElement ? PATHS.fullOff : PATHS.fullOn), run: toggleFull })
    items.push(null, { text: t('shortcuts'), key: 'shortcuts', icon: symbol(keyIcon), run: showKeys }, launch('settings'))
    menu(e, items)
  })
  area.append(widgets.grid, launcher.root, preview, dock)
  desk.append(bar, area)
  root.replaceChildren(desk)
  render()

  startStatus()

  current = {
    dispose() {
      for (const w of Object.values(wins)) w.inst.dispose?.()
      for (const s of stops) s()
      stopStatus()
      if (document.fullscreenElement) document.exitFullscreen().catch(() => {})
    },
  }
}
