// The live screen, with keys sent to the device while "Steruj klawiaturą" is on.
import { device, localNow, onStatus, overWifi } from './device.js'
import { download, h, icon } from './dom.js'
import { t } from './i18n.js'
import { draw, sendKey, watch } from './live.js'
import { hint as shortcutHint, keyLabel } from './shortcuts.js'

const NAMED = { ArrowUp: 0xF700, ArrowDown: 0xF701, ArrowLeft: 0xF702, ArrowRight: 0xF703,
  Enter: 13, Escape: 27, Backspace: 8, Tab: 9, Delete: 127 }
// Alt and a letter give the Polish letter, as on the device, whatever the computer's layout.
const POLISH = { KeyA: 'ą', KeyC: 'ć', KeyE: 'ę', KeyL: 'ł', KeyN: 'ń', KeyO: 'ó', KeyS: 'ś', KeyX: 'ź', KeyZ: 'ż' }

// The os_key_t code and held bits of a key of the computer, or null for one the device lacks.
export function keyOf(e) {
  const accent = e.altKey && POLISH[e.code]
  const code = accent ? (e.shiftKey ? accent.toUpperCase() : accent).codePointAt(0)
    : NAMED[e.key] ?? ([...e.key].length === 1 ? e.key.codePointAt(0) : 0)
  if (!code || code > 0xFFFF) return null
  return { code, held: e.shiftKey | e.ctrlKey << 1 | e.altKey << 2 }
}

export function makeScreen(body, { frame: join }) {
  const canvas = h('canvas', { width: 240, height: 135, class: 'live', role: 'img', 'aria-label': t('liveAlt') })
  const app = h('strong')
  const status = h('span', { role: 'status' })
  const note = h('p', { class: 'live-note', hidden: true })
  const state = h('div', { class: 'live-state' }, app, status)
  let keys = false, focused = false, drawn = false, visible = false, paused = false, lastEsc = 0
  let stop = null, connection = '', screen = 'on'
  const down = new Map()
  const label = (button, id) => {
    button.setAttribute('aria-label', t(id))
    button.lastElementChild.textContent = t(id)
  }
  function action(id, path, onClick) {
    const b = h('button', { type: 'button', class: 'btn', onClick }, icon(path), h('span'))
    label(b, id)
    return shortcutHint(b, id, 'screen')
  }
  const pause = action('screenPause', 'M5 3v10M11 3v10', togglePause)
  const toggle = action('kbdOff', 'M1 3h14v10H1zM4 6h.1M8 6h.1M12 6h.1M5 10h6', () => setKeys(!keys))
  const padButton = action('screenPad', 'M6 2h4v4h4v4h-4v4H6v-4H2V6h4z', () => {
    pad.hidden = !pad.hidden
    padButton.setAttribute('aria-pressed', String(!pad.hidden))
    padButton.classList.toggle('on', !pad.hidden)
  })
  padButton.setAttribute('aria-pressed', 'false')
  const pad = h('div', { class: 'live-pad', hidden: true, role: 'group', 'aria-label': t('screenPad') },
    ['Escape', 'ArrowLeft', 'ArrowUp', 'ArrowDown', 'ArrowRight', 'Enter'].map(key =>
      h('button', { type: 'button', text: keyLabel(key), onClick: () => {
        sendKey(NAMED[key], 0, 'press')
        sendKey(NAMED[key], 0, 'release')
      } })))
  const shot = action('shot', 'M1 5h3l1-2h6l1 2h3v8H1zM10.5 9a2.5 2.5 0 1 1-5 0 2.5 2.5 0 1 1 5 0', screenshot)
  const showApp = s => {
    if (!paused) app.textContent = s?.app?.name || 'Cardputer'
    describe()
  }
  const unsubscribe = onStatus(showApp)

  // Over Wi-Fi the device takes no keys, as others there could send them.
  function describe() {
    const air = overWifi(), live = connection === 'live' && !paused && screen === 'on'
    const hidden = connection === 'live' && !paused && !live && (screen === 'off' ? 'screenDark' : 'screenPrivate')
    state.classList.toggle('on', live)
    toggle.hidden = padButton.hidden = air
    if (air) pad.hidden = true
    pad.inert = !live
    toggle.disabled = !live || air
    padButton.disabled = air
    note.hidden = !hidden
    note.textContent = hidden ? t(hidden) : ''
    shot.disabled = !!hidden || !drawn
    status.textContent = t(paused ? 'screenPaused' : hidden ? hidden + 'Short'
      : live ? keys ? 'kbdHintOn' : air ? 'screenAir' : 'kbdHintOff'
      : connection === 'busy' ? 'busyLong' : connection === 'off' ? 'offlineShort' : 'connecting')
  }

  function togglePause() {
    paused = !paused
    pause.replaceChild(paused ? icon('M4 2l9 6-9 6z', { fill: true }) : icon('M5 3v10M11 3v10'), pause.firstChild)
    updateStream()
  }

  function updateStream() {
    if (visible && !paused) {
      showApp(device.status)
      stop ??= watch(frame)
    } else {
      if (keys) setKeys(false)
      stop?.()
      stop = null
      connection = ''
    }
    const id = paused ? 'resume' : 'pause'
    label(pause, id)
    shortcutHint(pause, 'screenPause', 'screen', t(id))
    describe()
  }

  function setKeys(on) {
    if (!on) releaseAll()
    lastEsc = 0
    keys = on
    label(toggle, on ? 'kbdOn' : 'kbdOff')
    toggle.setAttribute('aria-pressed', String(on))
    toggle.classList.toggle('on', on)
    canvas.classList.toggle('ring', on)
    describe()
    if (on) {
      toggle.title = t('kbdHintOn')
      delete toggle.dataset.shortcut
      toggle.removeAttribute('aria-keyshortcuts')
    } else shortcutHint(toggle, 'kbdOff', 'screen')
  }
  function releaseAll() {
    for (const [code, held] of down.values()) sendKey(code, held, 'release')
    down.clear()
  }

  // Keys go to the device only while this window is in front and nothing on the page takes text.
  const taking = e => keys && focused && !e.metaKey && !e.target.closest?.('input, textarea, select, [role=menu], dialog')
  function keydown(e) {
    if (!taking(e)) return
    const k = keyOf(e)
    if (!k) return
    e.preventDefault()
    e.stopPropagation()
    if (e.key === 'Escape' && !e.repeat) {
      if (lastEsc && performance.now() - lastEsc < 700) {
        lastEsc = 0
        return setKeys(false)
      }
      lastEsc = performance.now()
    }
    if (e.repeat && down.has(e.code)) return sendKey(k.code, k.held, 'repeat')
    down.set(e.code, [k.code, k.held])
    sendKey(k.code, k.held, 'press')
  }
  function keyup(e) {
    const k = down.get(e.code)
    if (!k) return
    down.delete(e.code)
    sendKey(k[0], k[1], 'release')
  }
  window.addEventListener('keydown', keydown, true)
  window.addEventListener('keyup', keyup, true)
  window.addEventListener('blur', releaseAll)

  function screenshot() {
    const s = new Date(localNow() * 1000).toISOString().slice(0, 19).replace('T', '-').replaceAll(':', '')
    canvas.toBlob(b => b && download(b, `sumios-${s}.png`), 'image/png')
  }

  function frame(l) {
    const fresh = l.frames && !drawn
    if (l.frames) {
      draw(canvas)
      drawn = true
    }
    if (connection === l.state && screen === l.screen && !fresh) return
    connection = l.state
    screen = l.screen
    if (keys && (connection !== 'live' || screen !== 'on')) setKeys(false)
    else describe()
  }

  setKeys(false)
  body.classList.add('screen-pane')
  body.append(state, h('div', { class: 'live-box' }, canvas, note), pad,
    h('div', { class: 'live-actions' }, pause, toggle, padButton, shot))
  join({ bar: state })

  return {
    open(action) { if (action === 'resume' && paused) togglePause() },
    commands: { kbdOff: () => toggle.click(), shot: () => shot.click(), screenPause: togglePause, screenPad: () => padButton.click() },
    active(on, shown) {
      focused = on
      if (!on) releaseAll()
      if (visible !== shown) {
        visible = shown
        updateStream()
      }
    },
    dispose() {
      unsubscribe()
      releaseAll()
      stop?.()
      window.removeEventListener('keydown', keydown, true)
      window.removeEventListener('keyup', keyup, true)
      window.removeEventListener('blur', releaseAll)
    },
  }
}
