// The front ends run inside the paired Portal. One dispatch per user action,
// even when another service is busy.
import { h } from './dom.js'
import { t } from './i18n.js'
import { el, button, options, call, rows, accountForm, tool } from './service.js'
import { showPlayer } from './win-nami.js'
import { showHost } from './win-host.js'

export function makeService(id, body, ctx, first) {
  const panel = el('svc-panel')
  const head = el('svc-context')
  const status = h('div', { class: 'svc-status', role: 'status' })
  const toolbar = el('svc-top', head,
    tool('reload', t('prefsReload'), () => open()),
    tool('account', t('netAccount'), () => open('settings')))
  const root = el('svc svc-' + id, toolbar, panel, status)
  body.append(root)
  let live = true, busy = false, edited = false, view = 0, leave = () => {}
  let index = 0, hosts = []
  const initial = () => el('svc-name', t('netTitle_' + id))
  const alive = () => live
  const send = (action, arg, binary) => call(id, action, arg, alive, binary)
  const say = s => { status.textContent = s }
  const dirty = () => edited
  const check = () => !edited || window.confirm(t('keyDiscard'))
  function clear() {
    leave()
    view++
    edited = false
    leave = () => {}
    head.replaceChildren(initial())
    panel.replaceChildren()
    panel.onscroll = null
    panel.scrollTop = 0
    root.classList.remove('detail', 'config')
  }
  async function run(task) {
    if (busy || !live) return
    busy = true
    root.setAttribute('aria-busy', 'true')
    panel.inert = toolbar.inert = true
    say(t('loading') + '…')
    try {
      const result = await task()
      say(result ?? '')
    } catch (e) {
      if (!live) return
      const code = e.body?.code
      if (e.word === 'https') {
        clear()
        panel.append(el('svc-guide', initial(), h('h2', { text: t('netHttps') }), h('p', { text: t('netTlsSteps') }),
          h('code', { text: 'https://' + location.hostname })))
        say('')
      } else if (code === -2 && !root.classList.contains('config')) {
        await settings().catch(() => say(t('netFailure')))
        say(t('netSetup'))
      } else {
        const word = ({ '-3': 'netOffline', '-4': 'netDenied', '-6': 'netLimit', '-7': 'netBusy', '-8': 'netChanged' })[code]
        const message = t(word || 'netFailure')
        if (!panel.childElementCount) {
          panel.append(el('svc-guide', h('h2', { text: t('netConnectError') }), h('p', { text: message }),
            el('svc-actions', button(t('netAccount'), () => open('settings')), button(t('netRetry'), () => open(), 'primary'))))
          say('')
        } else say(message)
      }
    } finally {
      panel.inert = toolbar.inert = busy = false
      root.removeAttribute('aria-busy')
    }
  }

  async function settings() {
    const source = await send('settings')
    clear()
    root.classList.add('config')
    head.replaceChildren(el('svc-name', t('netAccount')))
    const form = accountForm(id, source, ini => run(async () => {
      if (new TextEncoder().encode(ini).length >= 4096) return t('netLimit')
      await send('save', ini)
      index = 0
      clear()
      if (ini) await home()
      else await settings()
      return t('netSaved')
    }), () => {
      edited = false
      if (!source) ctx.close()
      else open()
    })
    form.addEventListener('input', () => { edited = true })
    form.addEventListener('change', () => { edited = true })
    form.addEventListener('click', e => {
      if (e.target.closest('.remove,.svc-add')) edited = true
    })
    panel.append(form)
  }
  function choose(i) {
    if (i !== index && check()) {
      index = i
      run(home)
    }
  }
  async function home() {
    clear()
    hosts = rows(await send(id === 'nami' ? 'servers' : 'hosts'))
    if (!hosts.length) return settings()
    if (index >= hosts.length) index = 0
    head.append(options(hosts.map(r => r[0]), index, choose, t('netProfile')))
    const version = view
    const ui = { id, panel, index, hosts, send, run, ctx,
      current: () => live && version === view, onLeave: fn => { leave = fn } }
    if (id === 'nami') await showPlayer(ui)
    else await showHost(ui)
  }
  function open(arg) {
    if (check()) run(arg === 'settings' ? settings : home)
  }
  open(first)
  return {
    open, dirty, commands: { prefsReload: () => open() },
    dispose() { live = false; leave(); panel.replaceChildren() },
  }
}
