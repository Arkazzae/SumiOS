// Files between the memory card and the server of an app window. The window asks, the Portal shows
// what would go where, outside the window's frame, and makes the call itself. The window never
// gives a card path and never learns a name on the card. ext-bridge.js checks what it asks.
import { list } from './api.js'
import { h } from './dom.js'
import { FILE_MAX, PICK_MAX, fileNameOk } from './ext-bridge.js'
import { size, t } from './i18n.js'
import { button, el, label, rows } from './service.js'

const REFUSALS = 2 // In a row. Then the window has to be opened again to ask.
const PAUSE = 500 // Milliseconds before a yes counts, so that a click meant for the window is not one.
const reasons = { '-3': 'netOffline', '-4': 'netDenied', '-7': 'netBusy', '-8': 'moveTaken' }
const fail = word => { throw Object.assign(Error(word), { word }) }

// The questions of one window. `root` holds its frame. `send(action, arg)` calls the app's service.
export function makeFolder(folder, root, send) {
  let refused = 0, close = null

  // Stands in the place of the frame until it is answered. A view that goes away means no.
  function question(title, where, yes, content, wait) {
    return new Promise(resolve => {
      const frame = root.querySelector('.ext-frame')
      const answer = value => {
        close = null
        clearTimeout(timer)
        view.remove()
        frame.hidden = false
        resolve(value)
      }
      const no = button(t('cancel'), () => answer(false)), ok = button(yes, () => answer(true), 'primary')
      const view = el('svc file-ask', el('svc-panel', el('svc-settings', h('h2', { text: title }),
        el('svc-help', where), content, el('svc-actions', no, ok))))
      view.addEventListener('keydown', e => {
        if (e.key !== 'Escape') return
        e.stopPropagation()
        answer(false)
      })
      ok.disabled = true
      const timer = wait ? setTimeout(() => { ok.disabled = false }, PAUSE) : 0
      if (!wait) content.addEventListener('change', () => {
        const n = content.querySelectorAll(':checked').length
        ok.disabled = !n || n > PICK_MAX
      })
      const focused = document.activeElement === frame
      root.querySelector('.file-results')?.remove()
      frame.hidden = true
      root.append(view)
      if (focused) no.focus()
      close = () => answer(false)
    })
  }
  const line = (file, ...more) => h('label', {}, ...more, label(file.name), h('small', { text: size(file.size) }))

  async function pick(where) {
    const { entries } = await list(folder).catch(e => {
      if (e.word === 'missing') return { entries: [] }
      throw e
    })
    const files = entries.filter(f => !f.dir && f.size <= FILE_MAX && fileNameOk(f.name))
    const boxes = files.map(() => h('input', { type: 'checkbox' }))
    const content = el('svc-profile', ...files.map((f, i) => line(f, boxes[i])))
    if (!files.length) content.append(el('svc-empty', t('moveNone', { folder })))
    if (!await question(t('moveChoose', { folder, n: PICK_MAX }), where, t('moveNext'), content)) return null
    return files.filter((_, i) => boxes[i].checked)
  }

  // One after another. The first that fails is the last one tried, and each says how it went.
  async function upload(files, start, alive) {
    const states = files.map(() => h('small', { text: t('moveWaiting') }))
    const note = el('svc file-results', el('svc-profile', ...files.map((f, i) => h('div', {}, label(f.name), states[i]))),
      button(t('close'), () => note.remove()))
    note.setAttribute('role', 'status')
    root.append(note)
    for (const [i, f] of files.entries()) {
      states[i].textContent = t('moveSending')
      try {
        if (!alive()) fail('closed')
        await send('put', start + f.name + '\n' + f.size)
        states[i].textContent = t('moveSent')
      } catch (e) {
        states[i].textContent = t(reasons[e.body?.code] ?? 'netFailure')
        for (const rest of states.slice(i + 1)) rest.textContent = t('moveSkipped')
        throw e
      }
    }
  }

  // `asked` passed the bridge's checks. Gives done or cancelled.
  async function transfer(asked, alive) {
    if (refused >= REFUSALS) fail('blocked')
    const host = rows(await send('hosts', ''))[asked.profile]?.[0]
    if (!host) fail('denied')
    if (!alive()) fail('closed')
    const where = t('moveWhere', { host, path: '/' + asked.folder })
    const start = asked.profile + '\n' + (asked.folder && asked.folder + '/')
    const files = asked.op === 'receive' ? [asked] : await pick(where)
    if (!alive()) fail('closed')
    const title = t(asked.op === 'receive' ? 'moveReceive' : 'moveSend', { folder, n: files?.length })
    if (!files || !await question(title, where, t(asked.op === 'receive' ? 'moveGet' : 'movePut'),
      el('svc-profile', ...files.map(f => line(f))), true)) {
      refused++
      return 'cancelled'
    }
    if (!alive()) fail('closed')
    refused = 0
    if (asked.op === 'receive') await send('get', start + asked.name + '\n' + asked.size)
    else await upload(files, start, alive)
    return 'done'
  }
  return { transfer, stop: () => close?.() }
}
