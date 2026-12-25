// The accounts of apps on a device that lists them itself: the profiles of the services, and what
// an app with a `network` section in its app.json connects to and keeps. Settings loads this only
// when the device says that it has them.
import { get, request } from './api.js'
import { accountForm, button, fieldName } from './account-form.js'
import { deviceIcon } from './device-app.js'
import { h, icon } from './dom.js'
import { errorText, language, t } from './i18n.js'
import { SERVICES } from './services.js'

const LIMIT = 4096 // Bytes of a form, as SETTINGS_BODY in the device.
const ERRORS = { '-4': 'netDenied', '-6': 'netLimit', '-8': 'accMoved' }

// The strings of a section, as targets/s3/svc/rules.h describes them.
function readSection(parts) {
  const of = letter => parts.filter(p => p[0] === letter).map(p => p.slice(1))
  return { fields: of('f'), allowed: of('H'), others: of('h'), auth: of('a')[0] }
}
const setBy = host => host[0] === '{'
const plain = field => field.replace(/[?!*]/g, '')

// "api.example.com, cdn.example.com", with a word for the hosts that the owner types: `words` has
// it after other names and alone.
function hostWords(hosts, [joined, alone]) {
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
  add('accMoreHosts', without(hosts(now), hosts(before)), words)
  add('accLessHosts', without(hosts(before), hosts(now)), words)
  add('accMoreFields', without(names(now), names(before)), labels)
  add('accLessFields', without(names(before), names(now)), labels)
  if (now.auth !== before.auth || without(now.allowed, before.allowed).some(host => before.others.includes(host)) ||
    without(now.others, before.others).some(host => before.allowed.includes(host)))
    lines.push(t('accSignIn'))
  return lines.length ? lines : [t('accFields')]
}

export function makeAccounts(panel) {
  const status = h('p', { class: 'account-status', role: 'status' })
  const list = h('div', { class: 'account-list' }), form = h('div', { class: 'svc account-form', hidden: true })
  let busy = false
  panel.replaceChildren(status, list, form)

  async function run(action) {
    if (busy) return
    busy = true
    status.dataset.error = false
    status.textContent = t('loading')
    try {
      await action()
      status.textContent = ''
    } catch (e) {
      status.dataset.error = true
      status.textContent = e.word === 'service' ? t(ERRORS[e.body.code] ?? 'netFailure') : errorText(e)
    } finally {
      busy = false
    }
  }

  async function service(id, action, rest = '') {
    if (new TextEncoder().encode(rest).length >= LIMIT)
      throw Object.assign(Error('limit'), { word: 'service', body: { code: -6 } })
    return (await request('POST', '/api/service', { body: [id, action, rest].join('\n') })).text()
  }

  async function load() {
    const { apps } = await get('/api/apps?accounts=1')
    list.replaceChildren(...apps.map(app => h('button', { type: 'button', onClick: () => run(() => open(app)) },
      deviceIcon(app, 'shop-icon'),
      h('span', {}, h('strong', { text: app.name }), app.agreed === false ? h('small', { text: t('accNew') }) : null),
      icon('M6 3l5 5-5 5'))))
    if (!apps.length) list.append(h('p', { class: 'quiet', text: t('accNone') }))
    list.hidden = false
    form.hidden = true
    form.replaceChildren()
  }
  const back = () => run(load)

  async function open(app) {
    const send = (action, rest) => run(async () => {
      await service(app.id, action, rest)
      await load()
    })
    const parts = app.account === 'app' ? await declared(app, send) : [await profiles(app, send)]
    form.replaceChildren(h('h2', { text: app.name }), ...parts)
    form.hidden = false
    list.hidden = true
    panel.scrollTop = 0
  }

  async function profiles(app, send) {
    let source = ''
    // No profile yet.
    try { source = await service(app.id, 'settings') } catch (e) { if (e.body?.code !== -2) throw e }
    const { account, examples, help } = SERVICES[app.id] ?? {}
    return accountForm({ id: app.id, account, examples, help: help?.[language()] ?? help?.en }, source, ini => send('save', ini), back)
  }

  async function declared(app, send) {
    const a = JSON.parse(await service(app.id, 'access')), s = readSection(a.section)
    const hosts = [...s.allowed, ...s.others], official = a.state === 'official', agreed = official || a.state === 'agreed'
    const p = text => h('p', { text }), out = []
    if (a.state === 'changed')
      out.push(p(t('accChanged')), ...(a.before ? changes(s, readSection(a.before)).map(p) : []))
    out.push(p(t('accConnects', { list: hostWords(hosts, t('accAndTo')) })))
    if (official) out.push(p(t('accOfficial')))
    if (s.auth && s.fields.some(f => f.includes('*')))
      out.push(p(s.others.length ? t('accSecrets', { list: hostWords(s.allowed, t('accAndOnly')) }) : t('accSecretsThere')))
    const forget = button(t('accForget'), () => { if (window.confirm(t('accForgetAsk'))) send('forget') })
    if (a.state === 'broken')
      return [...out, p(t('accBroken')), h('div', { class: 'svc-actions' }, button(t('cancel'), back), forget)]
    const servers = hosts.filter(setBy).map(host => host.slice(1, -1))
    const submit = !agreed ? t(s.fields.length ? 'accAgreeSave' : 'accAgree') : s.fields.length ? t('save') : ''
    out.push(accountForm({ id: app.id, account: s.fields.join(' '),
      app: { submit, servers, kept: servers.filter(name => s.allowed.includes('{' + name + '}')) } },
    { ...a.values, stored: a.stored.filter(name => !servers.includes(name)) },
    lines => send('agree', a.digest + '\n' + lines), back))
    if (agreed) out.push(button(t('accWithdraw'), () => send('withdraw')))
    // Without fields there is no account to forget.
    if (s.fields.length && (a.state !== 'new' || a.stored.length || Object.keys(a.values).length)) out.push(forget)
    return out
  }

  back()
}
