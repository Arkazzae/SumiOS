// Dev mode: whether it is on, a system pushed over Wi-Fi, and the device's log as it comes.
import { get, marked, send } from './api.js'
import { download, h, icon, PATHS } from './dom.js'
import { errorText, fold, t } from './i18n.js'

const LINES = 2000

export function makeDev(body) {
  const state = h('div', { class: 'dev-state' })
  const pick = h('button', { type: 'button', class: 'btn white', text: t('pickSystem'), disabled: true, onClick: () => input.click() })
  const input = h('input', { type: 'file', accept: '.bin,application/octet-stream', hidden: true, onChange: () => {
    if (input.files[0]) push(input.files[0])
    input.value = ''
  } })
  const bar = h('progress', { max: 1, value: 0, hidden: true })
  const result = h('p', { class: 'msg', role: 'status', 'aria-live': 'polite' })
  const log = h('div', { class: 'log', role: 'log', 'aria-live': 'off', tabindex: 0 })
  let query = '', count = 0
  const search = h('input', { type: 'search', placeholder: t('logFilter'), 'aria-label': t('logFilter'), onInput() {
    query = fold(search.value.trim())
    count = 0
    for (const row of log.children) {
      row.hidden = !matches(row.textContent)
      if (!row.hidden) count++
    }
    updateCount()
    log.scrollTop = log.scrollHeight
  } })
  const total = h('span', { class: 'quiet small', text: '0' })
  const save = h('button', { type: 'button', class: 'ib', disabled: true, 'aria-label': t('logExport'), title: t('logExport'),
    onClick() {
      const lines = [...log.children].filter(row => !row.hidden).map(row => row.textContent + '\n')
      if (lines.length) download(new Blob(lines, { type: 'text/plain;charset=utf-8' }), 'sumios-log.txt')
    } }, icon(PATHS.download))
  const pause = h('button', { type: 'button', class: 'btn quiet-btn', text: t('pause'), onClick: () => {
    paused = !paused
    pause.textContent = t(paused ? 'resume' : 'pause')
    if (!paused) flush()
  } })
  let on = false, paused = false, ws = null, retry = null, visible = false, pushing = false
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

  function matches(line) { return !query || fold(line).includes(query) }
  function updateCount() {
    total.textContent = String(count)
    save.disabled = !count
  }
  function add(line) {
    const cls = /^\S+ E /.test(line) ? 'e' : /^\S+ W /.test(line) ? 'w' : ''
    const show = matches(line)
    log.append(h('div', { class: cls, text: line, hidden: !show }))
    if (show) count++
    if (log.childElementCount > LINES) {
      if (!log.firstChild.hidden) count--
      log.firstChild.remove()
    }
  }
  function flush() {
    const stick = log.scrollTop + log.clientHeight >= log.scrollHeight - 8
    for (const line of held.splice(0)) add(line)
    updateCount()
    if (stick) log.scrollTop = log.scrollHeight
  }
  function connect(timer) {
    if (!visible) return
    const s = new WebSocket(`${location.protocol === 'https:' ? 'wss' : 'ws'}://${location.host}${marked('/api/log', timer)}`)
    ws = s
    s.onopen = () => {
      if (ws !== s) return
      // The server replays its log on every connection.
      log.replaceChildren()
      count = 0
      updateCount()
      held.length = 0
    }
    s.onmessage = e => {
      if (ws !== s) return
      // The first part may come as one message with many lines.
      for (const line of String(e.data).split('\n')) if (line) held.push(line)
      if (held.length > LINES) held.splice(0, held.length - LINES)
      if (!paused) flush()
    }
    s.onclose = e => {
      if (!visible || ws !== s) return
      ws = null
      if (e.code === 1008) return
      held.push(t('logClosed'))
      if (!paused) flush()
      retry = setTimeout(() => connect(true), 3000)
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
      h('div', { class: 'log-head' }, h('span', { class: 'quiet small', text: t('log') }), search, total, pause, save),
      log))
  return {
    visible(show) {
      if (visible === show) return
      visible = show
      if (show) {
        check()
        connect()
      } else {
        clearTimeout(retry)
        ws?.close()
        ws = null
      }
    },
  }
}
