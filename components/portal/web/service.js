// The clients use the paired device. No upstream URL is fetched by the browser.
import { request } from './api.js'
import { h, icon } from './dom.js'
import { t } from './i18n.js'
import { accountOf } from './extensions.js'

export const el = (cls, ...kids) => h('div', { class: cls }, ...kids)
export const button = (text, run, cls = '') => h('button', { type: 'button', class: cls, onClick: run }, text)
export const label = (text, cls = '') => h('span', { class: cls, text })
export const rows = s => s ? s.replace(/\n$/, '').split('\n').map(line => line.split('\t')) : []
export const options = (values, selected, pick, title) => h('select', {
  'aria-label': title, onChange: e => pick(+e.target.value),
}, values.map((name, i) => h('option', { value: i, selected: selected === i, text: name })))

const api = body => request('POST', '/api/service', { body })
const sleep = n => new Promise(resolve => setTimeout(resolve, n))
let queue = Promise.resolve()

// A second window queues locally. A rejected or ambiguous write is never replayed.
export function call(id, action, arg, alive) {
  async function operation() {
    if (!alive()) throw Error('closed')
    let res = await api([id, action, arg ?? ''].join('\n'))
    if (res.status === 202) {
      const ticket = await res.text()
      if (!/^[\da-f]{16}$/.test(ticket)) throw Error('ticket')
      const until = Date.now() + (id === 'ftp' ? 320000 : 80000)
      for (let i = 0; res.status === 202; i++) {
        await sleep(Math.min(110 + 70 * i, 650))
        if (!alive() || Date.now() > until) {
          await api('cancel\n' + ticket).catch(() => {})
          throw Error('cancel')
        }
        res = await api('poll\n' + ticket)
      }
    }
    return action === 'cover' ? new Uint8Array(await res.arrayBuffer()) : res.text()
  }
  const task = queue.then(operation)
  queue = task.catch(() => {})
  return task
}

const specs = {
  mail: 'user password host smtp? send! from?',
  nami: 'url user password',
  news: 'url',
  docker: 'host port? control!',
  ftp: 'host port? user password root? implicit! upload!',
  ssh: 'host port? user password pin',
}
const placeholders = {
  mail: { host: 'imap.gmail.com', smtp: 'smtp.gmail.com', user: 'user@example.com' },
  news: { url: 'https://example.com/feed.xml' },
  nami: { url: 'https://music.example.com' }, ssh: { pin: 'SHA256:…', port: '22' },
  docker: { port: '2376' }, ftp: { root: '/', port: '21' },
}

// A field label from the dictionaries, or the field's own name for a field only an app knows.
const fieldName = name => t('netField_' + name) === 'netField_' + name ? name : t('netField_' + name)

export function accountForm(id, source, save, cancel) {
  const form = accountOf(id, { spec: specs[id], examples: placeholders[id] ?? {} })
  // Fields that keep a stored secret when they stay the same.
  const kept = form.extension ? form.spec.split(' ').filter(f => !/[!*]/.test(f) && !['password', 'token'].includes(f.replace('?', '')))
    .map(f => f.replace('?', ''))
    : ['host', 'smtp', 'from', 'url', 'user', 'port', 'pin', 'repo', 'implicit']
  const groups = source.split('[profile]\n').filter(Boolean).map(block =>
    Object.fromEntries(block.trimEnd().split('\n').map(line => {
      const i = line.indexOf('=')
      return [line.slice(0, i), line.slice(i + 1)]
    })))
  const fields = el('svc-profiles')
  const add = button(t('netAdd'), () => profile({}), 'svc-add')
  const submit = h('button', { type: 'submit', class: 'primary', text: t('save') })
  const info = el('svc-help', t('net_' + id))
  function update() {
    add.hidden = fields.childElementCount >= (id === 'mail' ? 1 : 8)
    submit.textContent = t(fields.childElementCount ? 'save' : 'netDeleteAll')
  }
  function profile(data) {
    const group = h('fieldset', { class: 'svc-profile' })
    const remove = button(t('netRemove'), () => {
      group.remove()
      update()
    }, 'remove')
    group.append(h('legend', {}, data.name || t('netNew'), remove))
    for (const spec of ('name ' + form.spec).split(' ')) {
      const name = spec.replace(/[?!*]/g, ''), check = spec.endsWith('!')
      const secret = ['password', 'token'].includes(name) || spec.includes('*')
      const type = check ? 'checkbox' : secret ? 'password' : name === 'url' ? 'url' : name === 'port' ? 'number' : 'text'
      const input = h('input', { name, type, value: secret ? '' : data[name] || '', checked: check && data[name] === '1',
        required: !/[?!]/.test(spec), spellcheck: false, autocomplete: secret ? 'new-password' : 'off',
        min: type === 'number' ? 1 : null, max: type === 'number' ? 65535 : null, pattern: name === 'url' ? 'https://.+' : null,
        maxlength: name === 'name' ? 48 : name === 'url' ? 320 : secret ? 256 : 128,
        placeholder: form.examples[name] ?? (spec.includes('?') ? t('netOptional') : '') })
      group.append(h('label', { class: check ? 'check' : '' }, label(id === 'mail' && name === 'host' ? t('netImap') : fieldName(name)), input))
    }
    group.original = groups.indexOf(data)
    if (data.stored === '1') {
      const field = name => group.querySelector('input[name="' + name + '"]')
      const secret = field('password') || field('token') || group.querySelector('input[type=password]')
      const clearToken = h('input', { type: 'checkbox' })
      if (field('token')) group.append(h('label', { class: 'check' }, label(t('netClearToken')), clearToken))
      const sync = () => {
        const same = kept.every(key => {
          const input = field(key)
          if (!input) return true
          return input.type === 'checkbox' ? input.checked === (data[key] === '1') : input.value.trim() === (data[key] || '')
        })
        group.retain = same && !clearToken.checked && !secret.value
        secret.placeholder = same && !clearToken.checked ? '••••••••' : ''
        secret.required = !same && !clearToken.checked
        secret.disabled = clearToken.checked
      }
      group.addEventListener('input', sync)
      sync()
    }
    const smtp = group.querySelector('[name=smtp]')
    if (smtp) {
      const sync = () => { smtp.required = group.querySelector('[name=send]').checked }
      group.addEventListener('change', sync)
      sync()
    }
    fields.append(group)
    update()
  }
  for (const group of groups.length ? groups : [{}]) profile(group)
  return h('form', { class: 'svc-settings', onSubmit(e) {
    e.preventDefault()
    const ini = [...fields.children].map(group => {
      const lines = [...group.querySelectorAll('input[name]')].map(input => input.name + '=' +
        (input.type === 'checkbox' ? Number(input.checked) : input.disabled ? '' : input.type === 'password' ? input.value : input.value.trim()))
      if (group.retain) lines.push('keep=' + group.original)
      return '[profile]\n' + lines.join('\n') + '\n'
    }).join('')
    if (groups.length > fields.childElementCount && !window.confirm(t('netDeleteAsk'))) return
    save(ini)
  } }, info,
  groups.some(group => group.stored === '1') ? el('svc-help', t('netSecret')) : null,
  fields, el('svc-actions', add, button(t('cancel'), cancel), submit))
}

export const tools = {
  reload: 'M13.5 6A5.7 5.7 0 1 0 13 11M13.5 2v4h-4',
  account: 'M3 14v-1a5 4 0 0 1 10 0v1M11 5a3 3 0 1 1-6 0 3 3 0 0 1 6 0',
  back: 'M10 3L5 8l5 5', next: 'M6 3l5 5-5 5', search: 'M11 11l3 3M12 7a5 5 0 1 1-10 0 5 5 0 0 1 10 0',
}
export function tool(key, title, action) {
  return h('button', { type: 'button', class: 'svc-tool', title, 'aria-label': title, onClick: action }, icon(tools[key], { size: 18 }))
}
