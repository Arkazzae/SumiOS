// The bar at the top, as on a Mac: the system, the active app and its menus on the left, and on
// the right the workspaces, the state of the Cardputer, the search and the clock.
import { deviceApps, launchDeviceApp } from './device-app.js'
import { device, localNow } from './device.js'
import { batteryIcon, h, icon, PATHS, wifiIcon } from './dom.js'
import { iconOf } from './extensions.js'
import { clock, longDate, shortDate, t } from './i18n.js'
import { look, setLook } from './look.js'
import { hint } from './shortcuts.js'

const TILES = 'M2.5 3h11v10h-11zM8 3v10M8 8h5.5', LOOSE = 'M2.5 5.5h7v7h-7zM6.5 5.5v-3h7v7h-4'
const SEARCH = 'M7 2.8a4.2 4.2 0 1 0 0 8.4 4.2 4.2 0 0 0 0-8.4zM10.2 10.2l3.3 3.3'
// The commands of each app in the menus. They are the ones of the shortcuts, so a menu shows the
// keys a person has set, and an app that cannot do something now does not list it.
const MENUS = {
  screen: { file: ['shot'], view: ['screenPause', 'screenPad', 'kbdOff'] },
  files: { file: ['newFolder', 'upload', null, 'menuRename', 'menuTerminal', 'menuDelete'], edit: ['keyFind'],
    view: ['fileList', 'fileGrid', null, 'prefsReload'], go: ['fileBack', 'fileForward', 'keyParent'] },
  notes: { file: ['newNote', 'save', 'saveCopy'], edit: ['noteSearch', null, 'noteChecklist', 'noteBullets', 'noteTick'],
    view: ['noteView', 'prefsReload'] },
  paint: { file: ['newDrawing', 'saveDevice', 'saveCopy'], edit: ['undo', 'redo'],
    view: ['paintGrid', null, 'paintIn', 'paintOut', 'paintFit'],
    tools: ['pencil', 'brush', 'spray', 'eraser', 'fill', 'pick', null, 'paintLine', 'paintRect', 'paintEllipse', 'paintSolid', null, 'paintHand', 'paintSwap'] },
  calendar: { file: ['calNew', 'save'], view: ['calToday', 'calPrev', 'calNext', null, 'prefsReload'] },
  flashcards: { file: ['cardsNew', 'save', 'saveCopy'], edit: ['cardsDelete'], view: ['prefsReload'] },
  reader: { file: ['bookAdd'], edit: ['bookSearch'], view: ['prefsReload'] },
  radio: { file: ['radioAdd', 'save'], edit: ['undo', null, 'radioUp', 'radioDown', null, 'menuDelete'], view: ['prefsReload'] },
  music: { file: ['musicNew', 'upload'], edit: ['menuDelete'], view: ['prefsReload'] },
  recorder: { edit: ['menuDelete'], view: ['prefsReload'] },
  sushi: { file: ['sushiSend'] },
  store: { edit: ['shopSearch'], view: ['shopRefresh'] },
  settings: { file: ['save'], edit: ['prefsSearch'] },
}
const NAMES = { file: 'menuFile', edit: 'menuEdit', view: 'menuView', go: 'menuGo', tools: 'tools' }

export function makeBar({ desk, menus, windows, popups, actions, resetDock }) {
  const { bindMenu, dismiss, refresh } = menus
  const picture = id => h('img', { src: iconOf(id), width: 18, height: 18, alt: '' })
  const plain = id => ({ text: t(id), key: id, run: () => actions.open(id) })
  const launch = id => ({ ...plain(id), icon: picture(id) })

  const system = h('button', { type: 'button', class: 'tb-system' }, h('img', { src: '/wordmark.svg', alt: 'SumiOS', width: 58, height: 13 }))
  const own = h('div', { class: 'tb-menus' })
  const rooms = h('div', { class: 'tb-rooms', role: 'group', 'aria-label': t('rooms') })
  const button = (cls, label, onClick, ...kids) => h('button', { type: 'button', class: cls, 'aria-label': label, onClick }, kids)
  const tiles = button('tb-tiles', t('tiles'), actions.tiles)
  const status = button('tb-status', t('statusMenu'), () => actions.panel('state', status))
  const finder = hint(button('tb-search', t('search'), () => actions.search(), icon(SEARCH, { size: 15, stroke: 1.5 })), 'search')
  const date = h('span', { class: 'tb-date' }), time = h('span')
  const day = button('tb-clock', t('calendar'), () => actions.panel('month', day), date, time)
  for (const el of [status, day]) {
    el.setAttribute('aria-haspopup', 'dialog')
    el.setAttribute('aria-expanded', 'false')
  }
  const root = h('header', { class: 'tb' }, h('nav', { class: 'tb-left', 'aria-label': t('menuBar') }, system, own),
    h('div', { class: 'tb-right' }, rooms, tiles, status, finder, day))

  // --- The menus ---

  const commands = (w, menu) => (w && MENUS[w.app.id]?.[menu] || []).map(key => key && w.inst.commands?.[key] ? { text: t(key), key, scope: w.app.id, run() {
    windows.focus(w)
    w.inst.commands?.[key]?.()
  } } : key && undefined).filter(item => item !== undefined)
  // Groups with a line between them, and none where a group has nothing to show.
  const groups = (...parts) => parts.map(part => part.filter((item, i) => item || i && part[i - 1] && part.slice(i).some(Boolean)))
    .filter(part => part.length).flatMap((part, i) => i ? [null, ...part] : part)

  const items = {
    file: w => groups(commands(w, 'file'), w ? [{ text: t('close'), key: 'close', run: () => windows.close(w.app.id) }]
      : [launch('files'), launch('notes'), launch('terminal')]),
    view: w => groups(commands(w, 'view'), [
      { text: t('tiles'), key: 'tiles', on: look.tiles, run: actions.tiles },
      { text: t('lookDark'), on: look.mode === 'dark', run: () => setLook({ mode: look.mode === 'dark' ? 'light' : 'dark' }) },
      { text: t('widgets'), key: 'widgets', run: actions.widgets }],
    [{ text: t('overview'), key: 'overview', on: windows.over, run: () => windows.overview() },
      { text: t(windows.bare ? 'keyRestore' : 'showDesktop'), key: 'keyDesktop', run: actions.desktop },
      document.fullscreenEnabled && { text: t('full'), key: 'full', on: !!document.fullscreenElement, run: actions.full }].filter(Boolean)),
    window: w => groups(w ? windows.arrangement(w) : [], Object.values(windows.wins).map(o => ({ ...launch(o.app.id), key: null, on: o === w }))),
    cardputer: () => groups([launch('screen')], t('prefsTabs').map((text, panel) => ({ text, run: () => actions.open('settings', { panel }) })), apps()),
  }

  // What the Cardputer has comes when the menu is first opened. A device that does not say so
  // leaves the menu with its own settings.
  let installed = null, asked = false
  function apps() {
    if (!asked) {
      asked = true
      deviceApps().then(found => {
        installed = [...found.values()].sort((a, b) => a.name.localeCompare(b.name))
        refresh(deviceMenu)
      }, () => { asked = false })
    }
    return (installed ?? []).map(app => ({ text: app.name, run: async () => {
      try {
        await launchDeviceApp(app.id)
        actions.open('screen', 'resume')
      } catch { actions.open('launcher') }
    } }))
  }
  let deviceMenu

  bindMenu(system, () => groups([plain('launcher'), { text: t('search'), key: 'search', run: () => actions.search() }],
    [plain('settings'), plain('store'), { text: t('shortcuts'), key: 'shortcuts', run: actions.shortcuts }],
    resetDock().filter(Boolean), [{ text: t('logout'), run: actions.logout }]))

  let shown
  function drawMenus(w, page) {
    const key = w?.app.id ?? page
    if (key === shown) return
    shown = key
    if (own.querySelector('[aria-expanded=true]')) dismiss()
    const title = (text, list, cls = '') => {
      const el = h('button', { type: 'button', class: cls, text })
      bindMenu(el, list)
      return el
    }
    // The menu asks for the window when it opens: by then it may be another one of the same app.
    const now = () => windows.active()
    const name = title(t(key), () => {
      const w = now()
      if (page !== 'desk') return [{ text: t('desk'), run: actions.widgets }]
      if (!w) return groups([{ text: t('lookChange'), run: actions.look }], [{ text: t('overview'), key: 'overview', off: !Object.keys(windows.wins).length, run: () => windows.overview(true) }])
      const others = windows.seen().filter(o => o !== w)
      return [{ text: t('minimizeA', { name: t(w.app.id) }), key: 'minimize', run: () => windows.minimize(w) },
        { text: t('hideOthers'), off: !others.length, run: () => { for (const o of others) windows.minimize(o); windows.raise(w); windows.focus(w) } },
        null, { text: t('closeA', { name: t(w.app.id) }), key: 'close', run: () => windows.close(w.app.id) }]
    }, 'tb-name')
    name.setAttribute('aria-label', t('appActions', { name: name.textContent }))
    own.replaceChildren(name)
    if (page !== 'desk') return
    const mine = MENUS[w?.app.id] ?? {}
    for (const menu of ['file', 'edit', 'view', 'go', 'tools'])
      if (items[menu] || mine[menu]) own.append(title(t(NAMES[menu]), () => (items[menu] ?? (w => commands(w, menu)))(now())))
    own.append(title(t('menuWindow'), () => items.window(now())))
    own.append(deviceMenu = title('Cardputer', items.cardputer, 'tb-device'))
  }

  // --- The right end ---

  let lastStatus, lastTime
  function tick(s) {
    const now = localNow(), text = clock(now)
    if (s === lastStatus && text === lastTime) return
    lastStatus = s
    lastTime = text
    time.textContent = text
    date.textContent = shortDate(now)
    day.setAttribute('aria-label', longDate(now) + ', ' + text)
    const wifi = s?.wifi ? t('wifi', { name: s.wifi.name }) : t('noWifi')
    const battery = s?.battery && t(s.battery.charging ? 'charging' : 'battery', { n: s.battery.percent })
    status.replaceChildren(...s ? [
      s.usb === true ? h('span', { class: 'tb-usb', text: 'USB' }) : null,
      s.battery ? h('span', { text: s.battery.percent + '%' }) : null,
      s.battery ? batteryIcon(s.battery.percent) : null, s.wifi ? wifiIcon(s.wifi.bars) : null].filter(Boolean) : [icon(PATHS.maximize, { box: 14 })])
    const all = [battery, wifi].filter(Boolean).join(', ')
    status.title = all
    status.setAttribute('aria-label', t('statusMenu') + ': ' + all)
  }

  function drawRooms() {
    const list = windows.rooms
    rooms.replaceChildren(...list.map((room, n) => {
      const here = room === windows.room, free = n === list.length - 1 && !here
      const label = free ? t('roomNew') : t('room', { n: n + 1 }) + (here ? ', ' + t('overview') : '')
      return h('button', { type: 'button', 'data-room': n, 'aria-current': here ? 'true' : null, 'aria-label': label, title: label,
        onClick: () => here ? windows.overview() : windows.goRoom(room) }, free ? icon('M8 3.2v9.6M3.2 8h9.6', { size: 13 }) : String(n + 1))
    }))
  }

  let drawn = ''
  return {
    root, launch, tick,
    draw(w, page) {
      drawMenus(w, page)
      const now = windows.rooms.length + '/' + windows.rooms.indexOf(windows.room)
      if (now !== drawn) drawRooms()
      drawn = now
      if (tiles.getAttribute('aria-pressed') === String(look.tiles)) return
      tiles.setAttribute('aria-pressed', String(look.tiles))
      tiles.replaceChildren(icon(look.tiles ? TILES : LOOSE, { size: 16, stroke: 1.5 }))
      hint(tiles, 'tiles')
    },
  }
}
