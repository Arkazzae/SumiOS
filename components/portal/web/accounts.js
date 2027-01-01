// The accounts of apps on a device that lists them itself: the profiles of the services, and what
// an app with a `network` section in its app.json connects to and keeps.
import { get } from './api.js'
import { accountForm, failText, fieldName, serviceForm } from './account-form.js'
import { deviceIcon } from './device-app.js'
import { overWifi } from './device.js'
import { h, icon } from './dom.js'
import { extensions, iconOf } from './extensions.js'
import { t } from './i18n.js'
import { button, call } from './service.js'
import { SERVICES } from './services.js'

// The strings of a section, as targets/s3/svc/rules.h describes them.
function readSection(parts) {
  const of = letter => parts.filter(p => p[0] === letter).map(p => p.slice(1))
  return { fields: of('f'), allowed: of('H'), others: of('h').filter(host => host !== '+'), auth: of('a')[0],
    sends: parts.includes('h+') }
}
const setBy = host => host[0] === '{'
const plain = field => field.replace(/[?!*]/g, '')

// "api.example.com, cdn.example.com", with a word for the hosts that the owner types: `words` has
// it after other names and alone.
function hostWords(hosts, [joined, alone]) {
  if (hosts.includes('*')) return t('accAnyWeb')
  const fixed = hosts.filter(host => !setBy(host)).join(', ')
  return fixed + (hosts.some(setBy) ? fixed ? joined : alone : '')
}

// What a new version of an app asks for that the one before did not.
function changes(now, before) {
  const lines = [], hosts = s => [...s.allowed, ...s.others], names = s => s.fields.map(plain)
  const words = list => hostWords(list, t('accAnd'))
  const without = (a, b) => a.filter(x => !b.includes(x))
  const add = (key, list, show) => { if (list.length) lines.push(t(key, { list: show(list) })) }
  const labels = list => list.map(fieldName).join(', ')
  if (now.sends && !before.sends) lines.push(t('accSends'))
  add('accMoreHosts', without(hosts(now), hosts(before)), words)
  add('accLessHosts', without(hosts(before), hosts(now)), words)
  add('accMoreFields', without(names(now), names(before)), labels)
  add('accLessFields', without(names(before), names(now)), labels)
  if (now.auth !== before.auth || without(now.allowed, before.allowed).some(host => before.others.includes(host)) ||
    without(now.others, before.others).some(host => before.allowed.includes(host)))
    lines.push(t('accSignIn'))
  return lines.length ? lines : [t('accFields')]
}

// How it stands, beside the name of an app. A device without its card cannot tell.
function stateOf(app) {
  if (app.agreed === false) return h('small', { text: t('accNew') })
  const { profiles: n, label } = app
  return n === undefined ? null : h('span', { class: 'account-state', text: !n ? t('accNo')
    : n > 1 ? t(app.id === 'news' ? 'accFeeds' : 'accProfiles', { n }) : label ?? '' })
}

const picture = (app, size, cls) => extensions.has(app.id)
  ? h('img', { src: iconOf(app.id), alt: '', width: size, height: size }) : deviceIcon(app, cls)

export function makeAccounts(panel) {
  const status = h('p', { class: 'account-status', role: 'status' })
  const list = h('div', { class: 'account-list pref-group' }), form = h('div', { class: 'account-form', hidden: true })
  const cable = h('p', { class: 'needs-cable', text: t('e_cable'), hidden: true })
  let busy = false, edited = false
  panel.replaceChildren(status, cable, list, form)
  form.addEventListener('input', () => { edited = true })

  async function run(action) {
    if (busy) return
    busy = panel.inert = true
    status.dataset.error = false
    status.textContent = t('loading') + '…'
    try {
      await action()
      status.textContent = ''
    } catch (e) {
      status.dataset.error = true
      status.textContent = failText(e)
    } finally {
      busy = panel.inert = false
    }
  }
  const service = (id, action, rest) => call(id, action, rest, () => true)

  async function load() {
    const { apps } = await get('/api/apps?accounts=1')
    list.replaceChildren(...apps.map(app => h('button', { type: 'button', 'data-app': app.id, onClick: () => run(() => open(app)) },
      picture(app, 36, 'shop-icon'), h('strong', { text: app.name }), stateOf(app), icon('M6 3l5 5-5 5'))))
    if (!apps.length) list.append(h('p', { class: 'quiet', text: t('accNone') }))
    list.hidden = false
    cable.hidden = !overWifi()
    form.hidden = true
    form.replaceChildren()
    edited = false
  }
  async function back(sure) {
    if (sure !== true && edited && !window.confirm(t('keyDiscard'))) return
    const from = form.dataset.app
    await run(load)
    list.querySelector(`[data-app="${from}"]`)?.focus()
  }

  async function open(app) {
    const send = (action, rest) => run(async () => {
      await service(app.id, action, rest)
      await load()
    })
    const parts = app.account === 'app' ? await declared(app, send) : [await profiles(app)]
    form.dataset.app = app.id
    form.replaceChildren(h('div', { class: 'account-head' },
      h('button', { type: 'button', class: 'ib', 'aria-label': t('accBack'), title: t('accBack'), onClick: back }, icon('M10 3L5 8l5 5', { size: 18 })),
      picture(app, 32, 'shop-icon'), h('h2', { text: app.name, tabindex: '-1' })), ...parts)
    form.hidden = false
    list.hidden = true
    edited = false
    form.querySelector('h2').focus()
  }

  function profiles(app) {
    const { account, examples } = SERVICES[app.id] ?? {}
    return serviceForm({ id: app.id, account, examples, help: t('accHelp_' + app.id) },
      (action, rest) => service(app.id, action, rest), { run, done: load, cancel: back })
  }

  async function declared(app, send) {
    const a = JSON.parse(await service(app.id, 'access')), s = readSection(a.section)
    const hosts = [...s.allowed, ...s.others], official = a.state === 'official', agreed = official || a.state === 'agreed'
    const p = text => h('p', { text }), out = []
    if (a.state === 'changed')
      out.push(p(t('accChanged')), ...(a.before ? changes(s, readSection(a.before)).map(p) : []))
    out.push(p(t('accConnects', { list: hostWords(hosts, t('accAndTo')) })))
    if (s.sends && a.state !== 'changed') out.push(p(t('accSends')))
    if (official) out.push(p(t('accOfficial')))
    if (s.auth && s.fields.some(f => f.includes('*')))
      out.push(p(s.others.length ? t('accSecrets', { list: hostWords(s.allowed, t('accAndOnly')) }) : t('accSecretsThere')))
    const forget = button(t('accForget'), () => { if (window.confirm(t('accForgetAsk'))) send('forget') }, 'btn danger')
    if (a.state === 'broken')
      return [...out, p(t('accBroken')), h('div', { class: 'panel-foot' }, button(t('cancel'), back, 'btn'), forget)]
    const servers = hosts.filter(setBy).map(host => host.slice(1, -1))
    const submit = !agreed ? t(s.fields.length ? 'accAgreeSave' : 'accAgree') : s.fields.length ? t('save') : ''
    out.push(accountForm({ id: app.id, account: s.fields.join(' '), app: { submit, servers,
      kept: servers.filter(name => s.allowed.includes('{' + name + '}')),
      values: { ...a.values, stored: a.stored.filter(name => !servers.includes(name)) } } },
    { save: lines => send('agree', a.digest + '\n' + lines), cancel: back }))
    if (agreed) out.push(button(t('accWithdraw'), () => send('withdraw'), 'btn'))
    // Without fields there is no account to forget.
    if (s.fields.length && (a.state !== 'new' || a.stored.length || Object.keys(a.values).length)) out.push(forget)
    return out
  }

  return { load: () => { if (form.hidden) run(load) }, dirty: () => edited }
}
