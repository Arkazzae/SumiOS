// The front ends run inside the paired Portal. One dispatch per user action,
// with local filtering and selection even when another service is busy.
import { h, icon } from './dom.js'
import { t, fold } from './i18n.js'
import { el, label, button, options, call, rows, accountForm, tool, tools } from './service.js'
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
  const send = (action, arg) => call(id, action, arg, alive)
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
    if (id !== 'mail' && id !== 'news') {
      hosts = rows(await send(id === 'nami' ? 'servers' : 'hosts'))
      if (!hosts.length) return settings()
      if (index >= hosts.length) index = 0
      head.append(options(hosts.map(r => id === 'github' ? r[1] : r[0]), index, choose, t('netProfile')))
    }
    const version = view
    const ui = { id, panel, head, root, index, hosts, send, say, run, home, ctx,
      current: () => live && version === view, onLeave: fn => { leave = fn },
      changed: value => { edited = value }, check }
    if (id === 'nami') await showPlayer(ui)
    else if (['mail', 'github', 'news'].includes(id)) await inbox(ui)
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

const initials = name => label([...name][0]?.toUpperCase() || '·', 'svc-avatar hue-' + (name.charCodeAt(0) % 5))
const ghIcon = kind => icon(({
  p: 'M5 5a2 2 0 1 1-4 0 2 2 0 0 1 4 0M3 7v5M5 13a2 2 0 1 1-4 0 2 2 0 0 1 4 0M8 4h3q2 0 2 2v5M10 2L8 4l2 2M15 13a2 2 0 1 1-4 0 2 2 0 0 1 4 0',
  x: 'M14 8a6 6 0 1 1-12 0 6 6 0 0 1 12 0M6 6l4 4m0-4-4 4',
  i: 'M14 8a6 6 0 1 1-12 0 6 6 0 0 1 12 0M8 7.5v1',
})[kind], { size: 18 })

async function inbox(ui) {
  const { id, panel, head, root, send, index, run, check, changed } = ui
  const mail = id === 'mail', github = id === 'github'
  const items = rows(await send('list', github ? index : ''))
  const list = el('svc-list')
  const article = h('article', { class: 'svc-article' })
  const search = h('input', { type: 'search', placeholder: t('netSearch'), 'aria-label': t('netSearch'), onInput: draw })
  const actions = el('svc-tabs')
  head.append(h('label', { class: 'svc-search' }, icon(tools.search), search))
  panel.append(actions, el('svc-columns', list, article))
  let filter = '', selected = null
  const tab = (name, value) => {
    const b = button(name, () => {
      filter = value
      draw()
    })
    b.dataset.filter = value
    actions.append(b)
  }
  if (mail) {
    actions.append(button(t('netCompose'), () => compose(), 'primary'))
    tab(t('netInbox'), '')
    tab(t('netStars'), '*')
    tab(t('netUnread'), 'u')
  } else if (github) {
    tab('Inbox', '')
    tab('Issues', 'i')
    tab('Pull requests', 'p')
    tab('Actions', 'x')
  } else {
    tab(t('netAll'), '')
    for (const name of new Set(items.map(item => item[0]))) tab(name, name)
  }
  const back = () => {
    if (!check()) return
    changed(false)
    root.classList.remove('detail')
    selected = null
    article.replaceChildren()
    draw()
  }
  const detail = (row, ...kids) => {
    selected = row
    root.classList.add('detail')
    article.replaceChildren(...kids)
    article.scrollTop = 0
    draw()
  }
  function compose(row) {
    if (!check()) return
    const to = h('input', { type: 'email', name: 'to', required: true, maxlength: 150, value: row?.[4] || '' })
    const subject = h('input', { name: 'subject', maxlength: 140, required: true,
      value: row ? 'Re: ' + row[1].replace(/^re:\s*/i, '') : '' })
    const text = h('textarea', { name: 'text', required: true, maxlength: 3500, 'aria-label': t('netMessage') })
    const form = h('form', { class: 'svc-compose', onInput: () => changed(true), onSubmit(e) {
      e.preventDefault()
      if (!window.confirm(t('netSendAsk', { to: to.value }))) return
      const data = [to.value, subject.value, row?.[5] || ''].join('\t') + '\n' + text.value
      run(async () => {
        if (new TextEncoder().encode(data).length > 5900 || subject.value.includes('\t')) return t('netLimit')
        try { await send('send', data) } catch (e) {
          if (e.body?.code === -4) throw e
          return t('netUncertain')
        }
        changed(false)
        back()
        return t('netSent')
      })
    } }, h('h2', { text: t(row ? 'netReply' : 'netCompose') }),
    h('label', {}, t('netTo'), to), h('label', {}, t('netSubject'), subject), text,
    el('svc-actions', button(t('cancel'), back), h('button', { type: 'submit', class: 'primary', text: t('netSend') })))
    changed(false)
    detail(null, form)
    ;(row ? text : to).focus()
  }
  const star = r => {
    const on = r[3].includes('*')
    const b = button(on ? '★' : '☆', () => run(async () => {
      await send('star', r[5] + '\t' + Number(!on))
      r[3] = on ? r[3].replace('*', '') : r[3] + '*'
      draw()
      if (b.isConnected) b.replaceWith(star(r))
    }), 'svc-star' + (on ? ' on' : ''))
    b.setAttribute('aria-label', t(on ? 'netUnstar' : 'netStar'))
    return b
  }
  async function read(r, diff = false) {
    if (!check()) return
    const arg = github ? [index, r[1], r[4]].join('\t') : r[5]
    const reply = github || mail ? await send(diff ? 'diff' : 'read', arg) : r[3]
    const tools = el('svc-articlebar', tool('back', t('netBack'), back))
    const title = h('h2', { text: r[github ? 2 : 1] })
    const text = h('div', { class: 'svc-copy', text: reply || t('netNoText') })
    if (mail) {
      r[3] = r[3].replace('u', '')
      tools.append(star(r), button(t('netReply'), () => compose(r)))
    }
    if (github && r[1] === 'p') tools.append(button(diff ? t('netDetails') : t('netDiff'), () => run(() => read(r, !diff))))
    if (diff) {
      const [meta, ...lines] = reply.split('\n'), [file, plus, minus] = meta.split('\t')
      text.className = 'svc-diff'
      text.replaceChildren(el('diff-path', label(file), label(plus, 'added'), label(minus, 'deleted')),
        ...lines.map(line => h('div', { class: line.startsWith('+') ? 'ins' : line.startsWith('-') ? 'del' : line.startsWith('@@') ? 'hunk' : '', text: line || ' ' })))
    }
    const meta = github ? [r[3], r[5], r[6]] : [r[0], mail ? r[4] : '', r[2]]
    changed(false)
    detail(r, tools, title, el('svc-byline', mail ? initials(r[0]) : null, label(meta.filter(Boolean).join(' · '))), text)
  }

  function draw() {
    for (const b of actions.querySelectorAll('[data-filter]')) b.setAttribute('aria-pressed', String(b.dataset.filter === filter))
    const query = fold(search.value)
    const matching = items.filter(r => (!filter || (mail ? r[3].includes(filter) : r[github ? 1 : 0] === filter)) &&
      fold(r.join(' ')).includes(query))
    list.replaceChildren()
    for (const r of matching) {
      let content
      if (mail) content = [initials(r[0]), el('svc-main', h('strong', { text: r[0] }), label(r[1])), label(r[2], 'svc-date')]
      else if (github) content = [el('gh-' + r[1], ghIcon(r[1])), el('svc-main', h('strong', { text: r[2] }), label(r[5] + ' · ' + r[6])), label(r[3], 'svc-ref')]
      else content = [el('svc-main', h('strong', { text: r[1] }), label(r[0])), label(r[2], 'svc-date')]
      const item = el('svc-row', button(content, () => run(() => read(r)), 'svc-entry'), mail ? star(r) : null)
      item.classList.toggle('selected', selected === r)
      item.classList.toggle('unread', mail && r[3].includes('u'))
      list.append(item)
    }
    if (!matching.length) list.append(el('svc-empty', t('netEmpty')))
  }
  draw()
}
