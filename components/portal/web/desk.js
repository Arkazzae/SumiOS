// The desktop: the wallpaper with the widgets, the bar, the windows and the dock.
import { bytes, post } from './api.js'
import { makeBar } from './bar.js'
import { extensions, iconOf } from './extensions.js'
import { localNow, onStatus, refresh, startStatus, stopStatus } from './device.js'
import { dockGestures } from './dock.js'
import { h, icon, PATHS } from './dom.js'
import { clock, t } from './i18n.js'
import { later } from './later.js'
import { makeLauncher } from './launcher.js'
import { draw, live, peek } from './live.js'
import { loadDrawing, look, onLook, showLook, wallpaper } from './look.js'
import { makeMenu } from './menu.js'
import { fillMonth, fillState } from './panels.js'
import { makePopups } from './popup.js'
import { makeSearch } from './search.js'
import { handleShortcut, hint, makeShortcuts } from './shortcuts.js'
import { makeWidgets } from './widgets.js'
import { makeWindows } from './windows.js'
import { makeFiles } from './win-files.js'
import { makeNotes } from './win-notes.js'
import { makeExtension } from './win-ext.js'
import { makeScreen } from './win-screen.js'

// Sizes from the design: width, height of the content, and the least of each.
const CORE = [
  { id: 'screen', make: makeScreen, w: 732, h: 504, minW: 340, minH: 306 },
  { id: 'files', make: makeFiles, w: 960, h: 524, minW: 340, minH: 310 },
  { id: 'notes', make: makeNotes, w: 900, h: 530, minW: 360, minH: 320 },
  { id: 'paint', make: later(async () => (await import('./win-paint.js')).makePaint, 'win-paint'), w: 1040, h: 580, minW: 460, minH: 410 },
  { id: 'calendar', make: later(async () => (await import('./win-calendar.js')).makeCalendar, 'win-calendar'), w: 1000, h: 590, minW: 340, minH: 360 },
  { id: 'flashcards', make: later(async () => (await import('./win-flashcards.js')).makeFlashcards, 'win-flashcards'), w: 940, h: 560, minW: 340, minH: 340 },
  { id: 'reader', make: later(async () => (await import('./win-reader.js')).makeReader, 'win-reader'), w: 960, h: 570, minW: 340, minH: 360 },
  { id: 'radio', make: later(async () => (await import('./win-radio.js')).makeRadio, 'win-radio'), w: 860, h: 540, minW: 340, minH: 380 },
  { id: 'music', make: later(async () => (await import('./win-music.js')).makeMusic, 'win-music', 'sounds'), w: 900, h: 560, minW: 340, minH: 380 },
  { id: 'recorder', make: later(async () => (await import('./win-recorder.js')).makeRecorder, 'win-recorder', 'sounds'), w: 700, h: 560, minW: 340, minH: 360 },
  { id: 'sushi', make: later(async () => (await import('./win-sushi.js')).makeSushi, 'win-sushi'), w: 640, h: 440, minW: 340, minH: 320 },
  { id: 'store', make: later(async () => (await import('./win-store.js')).makeStore, 'win-store'), w: 1056, h: 660, minW: 330, minH: 310 },
  { id: 'settings', make: later(async () => (await import('./win-settings.js')).makeSettings, 'win-settings'), w: 860, h: 540, minW: 348, minH: 348 },
  { id: 'terminal', make: later(async () => (await import('./win-terminal.js')).makeTerminal), w: 704, h: 418, minW: 340, minH: 212, night: true },
]
// The core windows and the windows the apps brought.
const windowsOf = () => [...CORE,
  ...[...extensions].map(([id, declared]) => ({ id, service: true, night: true, w: declared.window[0], h: declared.window[1] + 48,
    minW: 326, minH: 370, make: makeExtension(id, declared) }))]
let APPS = windowsOf()
// These always have an icon in the dock, in this order. The others have one while they are open.
const PINNED = ['files', 'notes', 'paint', 'music', 'calendar', 'store', 'settings', 'terminal']

let current = null

export function hideDesk() {
  current?.dispose()
  current = null
}

export function showDesk(root, loggedOut) {
  hideDesk()
  APPS = windowsOf()
  const stops = []
  let page = 'desk'
  const desk = h('div', { class: 'desk' }, wallpaper)
  const menus = makeMenu(desk), { menu, dismiss } = menus
  const popups = makePopups(desk)
  stops.push(dismiss, () => popups.close(false))

  const toast = h('p', { class: 'toast', role: 'status' })
  let quiet
  function tell(text) {
    toast.textContent = text
    clearTimeout(quiet)
    quiet = setTimeout(() => { toast.textContent = '' }, 2600)
  }
  stops.push(() => clearTimeout(quiet))

  // --- The dock ---

  const dock = h('nav', { class: 'dock', 'aria-label': t('dock') })
  const holder = h('div', { class: 'dock-place' }, h('div', { class: 'dock-edge' }), dock)
  const dockItems = {}
  const windows = makeWindows({ apps: () => APPS, dock, tell, dockButton: id => {
    const item = dockItems[id]
    return !item || item.slot.hidden ? launchButton : item.button
  }, menu: appMenu, changed: redraw, rest: () => launchButton.focus({ preventScroll: true }) })
  const { wins } = windows
  const resetDock = () => gestures.changed ? [null, { text: t('restoreDock'), run: gestures.restore }] : []

  const showLauncher = () => { showPage('desk'); dismiss(); launcher.toggle(launchButton) }
  const launchButton = h('button', { type: 'button', class: 'dt', 'aria-label': t('launcher'), 'aria-haspopup': 'dialog', 'aria-expanded': 'false',
    onClick: showLauncher, onContextmenu: e => menu(e, [{ text: t('launcher'), run: showLauncher }, { text: t('store'), run: () => openApp('store') }, ...resetDock()]) },
  icon('M3.6 3.6h.01M8 3.6h.01M12.4 3.6h.01M3.6 8h.01M8 8h.01M12.4 8h.01M3.6 12.4h.01M8 12.4h.01M12.4 12.4h.01', { size: 28, stroke: 2.6 }))
  const dockButton = app => {
    const pinned = app.id === 'screen' || PINNED.includes(app.id)
    const picture = app.id === 'screen' ? glance()
      : h('img', { src: iconOf(app.id), alt: '', draggable: 'false', width: 38, height: 38, loading: pinned ? null : 'lazy' })
    const button = hint(h('button', { type: 'button', class: 'dt', onContextmenu: e => appMenu(e, app.id), onClick: () => {
      const w = wins[app.id]
      // The focused app goes down to the dock; any other comes up.
      if (w && w === windows.active() && !windows.over) windows.minimize(w)
      else openFromKeys(app.id)
    } }, picture), app.id, 'dock')
    const slot = h('div', { class: 'dock-item' + (app.id === 'screen' ? ' wide' : ''), hidden: !pinned }, button, h('span', { class: 'mark', 'aria-hidden': 'true' }))
    dockItems[app.id] = { slot, button, pinned }
    return slot
  }
  // The Cardputer itself: its clock, and its picture while the Screen window gets one. The dock
  // asks for none, as only one viewer may watch.
  let tick
  function glance() {
    const time = h('b'), canvas = h('canvas', { width: 240, height: 135, hidden: true })
    stops.push(peek(() => {
      canvas.hidden = live.state !== 'live' || live.screen !== 'on' || !live.frames
      if (!canvas.hidden) draw(canvas)
    }))
    tick = () => { time.textContent = clock(localNow()) }
    return h('span', { class: 'glance' }, time, canvas)
  }
  const [screen, ...others] = APPS, rank = app => (PINNED.indexOf(app.id) + 1 || 99)
  const icons = h('div', { class: 'dock-apps' }, others.sort((a, b) => rank(a) - rank(b)).map(dockButton))
  dock.append(h('div', { class: 'dock-item' }, hint(launchButton, 'launcher', 'dock')), dockButton(screen),
    h('span', { class: 'dock-sep', 'aria-hidden': 'true' }), icons)
  const gestures = dockGestures(dock, icons)
  stops.push(gestures.dispose)
  dock.addEventListener('keydown', e => {
    if (e.altKey || e.ctrlKey || e.metaKey || e.shiftKey) return
    const buttons = [...dock.querySelectorAll('.dock-item:not([hidden]) button')]
    const i = buttons.indexOf(e.target)
    const next = { ArrowRight: i + 1, ArrowLeft: i - 1, Home: 0, End: buttons.length - 1 }[e.key]
    if (i < 0 || next === undefined) return
    e.preventDefault()
    buttons[(next + buttons.length) % buttons.length].focus()
  })

  // --- What the bar, the menus and the keys do ---

  const reload = () => { refresh(); widgets.refresh() }
  function openApp(id, arg) {
    if (id === 'launcher') return showLauncher()
    popups.close(false)
    windows.open(id, arg, { openApp, menu })
  }
  function openFromKeys(id, arg) {
    showPage('desk')
    openApp(id, arg)
    if (id !== 'launcher') windows.focus(wins[id])
  }
  function appMenu(e, id) {
    const w = wins[id], items = []
    if (!w || w.min || w !== windows.active()) items.push({ text: t(w?.min ? 'menuRestore' : 'menuOpen'), run: () => openFromKeys(id) })
    if (id === 'settings') items.push({ text: t('dev'), key: 'dev', run: () => openFromKeys('settings', 'dev') })
    if (w) {
      if (!w.min) items.push({ text: t('minimize'), key: 'minimize', run: () => windows.minimize(w) })
      items.push(...windows.arrangement(w), null, { text: t('close'), key: 'close', run: () => windows.close(id) })
    }
    if (e.target.closest('.dock')) items.push(...resetDock())
    menu(e, items.filter((item, i) => item || i && items[i - 1]))
  }

  const shortcuts = makeShortcuts(desk, (section, search) => openFromKeys('settings', { section, search }))
  function showKeys() {
    dismiss()
    popups.close(false)
    shortcuts.show(page === 'desk' ? windows.active()?.app.id : 'desk', launchButton)
  }
  function toggleFull() {
    if (document.fullscreenElement) document.exitFullscreen().catch(() => {})
    else desk.requestFullscreen?.().catch(() => {})
  }
  async function logout() {
    try { await post('/api/logout') } catch {}
    loggedOut()
  }
  async function panel(kind, button) {
    dismiss()
    const box = h('section', { class: 'panel-box panel-' + kind, role: 'dialog', 'aria-label': t(kind === 'state' ? 'statusMenu' : 'calendar'), tabindex: -1 })
    if (!popups.toggle(box, { button, under: true })) return
    box.focus({ preventScroll: true })
    try {
      await (kind === 'state' ? fillState : fillMonth)(box, { openApp: openFromKeys, logout, toggleFull, popups })
    } catch { box.replaceChildren(h('p', { class: 'empty', role: 'status', text: t('e_offline') })) }
  }
  const actions = {
    open: openFromKeys, panel, logout, full: toggleFull, shortcuts: showKeys, search: () => { dismiss(); showPage('desk'); search.toggle() },
    tiles: () => { windows.setTiles(!look.tiles); tell(t(look.tiles ? 'tilesOn' : 'tilesOff')) },
    widgets: () => showPage(page === 'widgets' ? 'desk' : 'widgets'),
    desktop: () => { showPage('desk'); popups.close(false); windows.toggleDesktop() },
    look: () => openFromKeys('settings', { panel: 'look' }),
  }
  const bar = makeBar({ desk, menus, windows, popups, actions, resetDock })
  const widgets = makeWidgets({ openApp: openFromKeys, menu, showGallery: on => showPage(on ? 'widgets' : 'desk'), tick: s => { bar.tick(s); tick() } })
  const launcher = makeLauncher({ apps: () => APPS, openApp: openFromKeys, popups, menu })
  const search = makeSearch({ apps: () => APPS, openApp: openFromKeys, popups })
  stops.push(widgets.dispose, launcher.dispose, search.dispose)

  // The page of the widgets takes the place of the windows.
  function showPage(next) {
    if (next === page) return
    dismiss()
    popups.close(false)
    page = next
    const editing = page === 'widgets'
    desk.classList.toggle('editing', editing)
    holder.hidden = editing
    gestures.reset()
    windows.show(!editing)
    widgets.edit(editing)
    if (!editing) windows.focus()
  }

  // Called each time something about the windows changed.
  function redraw(a) {
    const name = t(a ? a.app.id : page)
    document.title = page !== 'desk' || a ? `${name}, SumiOS` : 'SumiOS'
    for (const { id } of APPS) {
      const w = wins[id], { slot, button, pinned } = dockItems[id]
      slot.hidden = !w && !pinned
      slot.dataset.state = !w ? 'closed' : w.min ? 'min' : w === a ? 'active' : 'open'
      button.setAttribute('aria-label', !w ? t('open', { name: t(id) }) : t(w.min ? 'minState' : 'openState', { name: t(id) }))
    }
    desk.classList.toggle('overview', windows.over)
    // Tiles cover the widgets, and a window that lies freely leaves them where they are.
    widgets.grid.classList.toggle('under', page === 'desk' && look.tiles && windows.seen().some(w => !w.float))
    holder.classList.toggle('away', look.hideDock)
    bar.draw(a, page)
  }
  stops.push(onLook(() => windows.render()))

  // --- The wallpaper and the keys ---

  // A click on it brings the windows back, and with the tiles off it also clears the desktop. The
  // press that dismisses a menu or a panel must do neither.
  let press = false
  const empty = e => e.target === windows.area || e.target === widgets.grid
  function rememberPress(e) {
    press = e.button === 0 && !desk.querySelector('[role=menu]') && !popups.open && page === 'desk' && empty(e)
  }
  document.addEventListener('pointerdown', rememberPress, true)
  stops.push(() => document.removeEventListener('pointerdown', rememberPress, true))
  windows.area.addEventListener('click', e => {
    if (press && empty(e) && !windows.over && (windows.bare || !look.tiles && windows.active())) windows.toggleDesktop()
    press = false
  })

  function keydown(e) {
    if (shortcuts.open) return
    const w = page === 'desk' ? windows.active() : null
    if (e.key === 'Escape' && !e.defaultPrevented) {
      const back = page !== 'desk' ? () => showPage('desk') : windows.over ? () => windows.overview(false) : windows.bare ? windows.toggleDesktop : null
      if (back) {
        e.preventDefault()
        return back()
      }
    }
    const step = (by, move) => {
      const next = windows.rooms[windows.rooms.indexOf(windows.room) + by]
      if (move && w) windows.moveTo(w, next)
      else if (!move) windows.goRoom(next)
    }
    const global = {
      search: actions.search, launcher: showLauncher, shortcuts: showKeys, widgets: actions.widgets, keyDesktop: actions.desktop,
      dev: () => openFromKeys('settings', 'dev'),
    }
    if (document.fullscreenEnabled) global.full = toggleFull
    for (const { id } of APPS) global[id] = () => openFromKeys(id)
    // With the search or a panel open the keys belong to it.
    if (popups.open) return handleShortcut(e, null, null, global)
    if (page === 'desk') Object.assign(global, {
      keyCycle: () => windows.cycle(1), keyReverse: () => windows.cycle(-1), tiles: actions.tiles, overview: () => windows.overview(),
      roomPrev: () => step(-1), roomNext: () => step(1), moveRoomPrev: () => step(-1, true), moveRoomNext: () => step(1, true),
      goLeft: () => windows.go('left'), goRight: () => windows.go('right'), goUp: () => windows.go('up'), goDown: () => windows.go('down'),
      swapLeft: () => windows.trade('left'), swapRight: () => windows.trade('right'), swapUp: () => windows.trade('up'), swapDown: () => windows.trade('down'),
    }, !w && { prefsReload: reload }, w && {
      minimize: () => windows.minimize(w), close: () => windows.close(w.app.id),
      ...windows.wide && { keyMax: () => windows.maximize(w) },
      ...windows.canTile(w) && { keyLeftHalf: () => windows.toSide(w, 'left'), keyRightHalf: () => windows.toSide(w, 'right') },
    })
    handleShortcut(e, windows.over ? null : w?.app.id, w?.inst.commands, global)
  }
  document.addEventListener('keydown', keydown)
  stops.push(() => document.removeEventListener('keydown', keydown))

  windows.area.addEventListener('contextmenu', e => {
    if (page !== 'desk' || e.defaultPrevented || e.target.closest('.win, .tw')) return
    const symbol = path => icon(path, { size: 18, stroke: 1.35 })
    const items = [bar.launch('files'), bar.launch('terminal'), null,
      { text: t('widgets'), key: 'widgets', icon: symbol('M2 2h5v5H2zM10 2h4v5h-4zM2 10h5v4H2zM10 10h4v4h-4z'), run: actions.widgets },
      { text: t('lookChange'), icon: symbol('M1.5 2.5h13v11h-13zM1.5 11l4-4 3 3 2-2 4 4M10.5 5.5h.1'), run: actions.look },
      { text: t('prefsReload'), key: !windows.active() && 'prefsReload', icon: symbol('M13 2v4H9M13 6a5.4 5.4 0 1 0 .1 3.8'), run: reload }]
    if (windows.active() || windows.bare) items.push({ text: t(windows.bare ? 'keyRestore' : 'showDesktop'), key: 'keyDesktop',
      icon: symbol('M2 3h12v8H2zM8 11v2M5.5 13h5'), run: actions.desktop })
    if (document.fullscreenEnabled) items.push({ text: t(document.fullscreenElement ? 'fullOff' : 'full'), key: 'full',
      icon: symbol(document.fullscreenElement ? PATHS.fullOff : PATHS.fullOn), run: toggleFull })
    menu(e, [...items, null, bar.launch('settings')])
  })

  windows.area.prepend(widgets.grid)
  desk.append(windows.area, windows.strip, bar.root, holder, toast)
  root.replaceChildren(desk)
  showLook()
  windows.render()
  loadDrawing(bytes)
  startStatus()

  current = {
    dispose() {
      windows.dispose()
      for (const stop of stops) stop()
      stopStatus()
      if (document.fullscreenElement) document.exitFullscreen().catch(() => {})
    },
  }
}
