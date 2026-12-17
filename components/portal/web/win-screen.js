// The live screen, with keys sent to the device while "Steruj klawiaturą" is on.
import { localNow } from './device.js'
import { download, h } from './dom.js'
import { t } from './i18n.js'
import { draw, live, sendKey, watch } from './live.js'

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

export function makeScreen(body) {
  const canvas = h('canvas', { width: 240, height: 135, class: 'live', role: 'img', 'aria-label': t('liveAlt') })
  const hint = h('span', { class: 'hint' })
  const status = h('p', { class: 'quiet small', role: 'status' })
  const toggle = h('button', { type: 'button', class: 'btn', 'aria-pressed': 'false', onClick: () => setKeys(!keys) })
  const shot = h('button', { type: 'button', class: 'btn', text: t('shot'), onClick: screenshot })
  let keys = false, focused = true, lastEsc = 0
  const down = new Map()

  function setKeys(on) {
    if (!on) releaseAll()
    keys = on
    toggle.textContent = t(on ? 'kbdOn' : 'kbdOff')
    toggle.setAttribute('aria-pressed', String(on))
    toggle.classList.toggle('on', on)
    canvas.classList.toggle('ring', on)
    hint.textContent = t(on ? 'kbdHintOn' : 'kbdHintOff')
  }
  function releaseAll() {
    for (const [code, held] of down.values()) sendKey(code, held, 'release')
    down.clear()
  }

  // Keys go to the device only while this window is in front and nothing on the page takes text.
  const taking = e => keys && focused && !e.metaKey && !e.target.closest?.('input, textarea, select')
  function keydown(e) {
    if (!taking(e)) return
    const k = keyOf(e)
    if (!k) return
    e.preventDefault()
    e.stopPropagation()
    if (e.key === 'Escape' && !e.repeat) {
      if (performance.now() - lastEsc < 700) {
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
    const c = h('canvas', { width: 240, height: 135 })
    draw(c)
    const s = new Date(localNow() * 1000).toISOString().slice(0, 19).replace('T', '-').replaceAll(':', '')
    c.toBlob(b => b && download(b, `sumios-${s}.png`), 'image/png')
  }

  const stop = watch(l => {
    if (l.frames) draw(canvas)
    shot.disabled = !l.frames
    status.textContent = l.state === 'busy' ? t('busyLong') : l.state === 'live' ? '' : t(l.state === 'off' ? 'offlineShort' : 'connecting')
  })

  setKeys(false)
  body.classList.add('pane', 'screen-pane')
  body.append(h('div', { class: 'live-box' }, canvas),
    h('div', { class: 'row' }, toggle, shot, h('div', { class: 'grow' }, status), hint))

  return {
    active(on) {
      focused = on
      if (!on) releaseAll()
    },
    dispose() {
      releaseAll()
      stop()
      window.removeEventListener('keydown', keydown, true)
      window.removeEventListener('keyup', keyup, true)
      window.removeEventListener('blur', releaseAll)
    },
  }
}
