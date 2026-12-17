// Dev mode: whether it is on, a system pushed over Wi-Fi, and the device's log as it comes.
import { get, send } from './api.js'
import { h } from './dom.js'
import { errorText, t } from './i18n.js'

const LINES = 2000

export function makeDev(body) {
  const state = h('div', { class: 'dev-state' })
  const pick = h('button', { type: 'button', class: 'btn white', text: t('pick'), disabled: true, onClick: () => input.click() })
  const input = h('input', { type: 'file', accept: '.bin,application/octet-stream', hidden: true, onChange: () => {
    if (input.files[0]) push(input.files[0])
    input.value = ''
  } })
  const bar = h('progress', { max: 1, value: 0, hidden: true })
  const result = h('p', { class: 'msg', role: 'status', 'aria-live': 'polite' })
  const log = h('div', { class: 'log', role: 'log', 'aria-live': 'off', tabindex: 0 })
  const pause = h('button', { type: 'button', class: 'btn quiet-btn', text: t('pause'), onClick: () => {
    paused = !paused
    pause.textContent = t(paused ? 'resume' : 'pause')
    if (!paused) flush()
  } })
  let on = false, paused = false, ws = null, retry = null, gone = false, pushing = false
  const held = []

  async function check() {
    try { on = (await get('/api/dev')).on } catch { on = false }
    state.classList.toggle('on', on)
    state.replaceChildren(h('span', { class: 'dev-word', text: t(on ? 'devOn' : 'devOff') }),
      h('span', { class: 'quiet', text: t(on ? 'devOnText' : 'devOffText') }))
    pick.disabled = !on || pushing
  }

  async function push(f) {
    pushing = true
    pick.disabled = true
    bar.hidden = false
    bar.value = 0
    result.className = 'msg'
    result.textContent = t('pushSending', { name: f.name, p: 0 })
    try {
      await send('POST', '/api/dev/system', f, {
        progress: p => {
          bar.value = p
          result.textContent = t('pushSending', { name: f.name, p: Math.round(p * 100) })
        },
        sent: () => {
          bar.removeAttribute('value')
          result.textContent = t('pushConfirm')
        },
      })
      result.textContent = t('pushDone')
    } catch (e) {
      result.classList.add('error')
      result.textContent = { declined: t('pushDeclined'), too_large: t('pushLarge'), dev_off: t('pushOff') }[e.word] ?? errorText(e)
    } finally {
      pushing = false
      bar.hidden = true
      check()
    }
  }

  // --- The log ---

  function add(line) {
    const cls = /^\S+ E /.test(line) ? 'e' : /^\S+ W /.test(line) ? 'w' : ''
    log.append(h('div', { class: cls, text: line }))
    while (log.childElementCount > LINES) log.firstChild.remove()
  }
  function flush() {
    const stick = log.scrollTop + log.clientHeight >= log.scrollHeight - 8
    for (const line of held.splice(0)) add(line)
    if (stick) log.scrollTop = log.scrollHeight
  }
  function connect() {
    if (gone) return
    const s = new WebSocket(`ws://${location.host}/api/log`)
    ws = s
    s.onmessage = e => {
      // The first part may come as one message with many lines.
      for (const line of String(e.data).split('\n')) if (line) held.push(line)
      if (held.length > LINES) held.splice(0, held.length - LINES)
      if (!paused) flush()
    }
    s.onclose = e => {
      if (gone || ws !== s) return
      ws = null
      if (e.code === 1008) return
      held.push(t('logClosed'))
      if (!paused) flush()
      retry = setTimeout(connect, 3000)
    }
  }

  body.classList.add('pane', 'dev-pane')
  body.append(state,
    h('section', { class: 'card-box' },
      h('h2', { text: t('pushTitle') }),
      h('p', { class: 'quiet', text: t('pushText') }),
      h('div', { class: 'row' }, pick, input, bar),
      result),
    h('section', { class: 'log-box', 'aria-label': t('log') },
      h('div', { class: 'log-head' }, h('span', { class: 'quiet small', text: t('log') }), pause),
      log))
  check()
  connect()
  return {
    dispose() {
      gone = true
      clearTimeout(retry)
      ws?.close()
    },
  }
}
