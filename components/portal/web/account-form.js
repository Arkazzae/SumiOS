// The form for an account that the device keeps: the profiles of a service, or the one account of
// an app that declares its hosts. The Portal of the native build carries this file in its one page
// (targets/s3/net/page.py), so it imports only `h` and `t`.
import { h } from './dom.js'
import { t } from './i18n.js'

export const el = (cls, ...kids) => h('div', { class: cls }, ...kids)
export const button = (text, run, cls = '') => h('button', { type: 'button', class: cls, onClick: run }, text)
export const label = (text, cls = '') => h('span', { class: cls, text })

// A field label from the dictionaries, or the field's own name for a field only an app knows.
export const fieldName = name => t('netField_' + name) === 'netField_' + name ? name : t('netField_' + name)

// `spec` has the id, the field list `account` as in app.json, `examples` and `help`. `source` is
// what the device keeps, without the secrets: the text of a service's profiles, or with `spec.app`
// an object of values, where `stored` lists the fields that the device keeps to itself.
//
// `spec.app` has the text of `submit`, or none when there is nothing to save, the fields `servers`
// that name a host, and those of them in `kept` that get the account. `save` then gets a line for
// each field but the secrets that stay.
export function accountForm({ id, account = '', examples = {}, help, app }, source, save, cancel) {
  const specs = ((app ? '' : 'name ') + account).split(' ').filter(Boolean)
  // Fields that keep a stored secret when they stay the same, as same_account() in the device has
  // them: all but the secrets, the switches that say what an account may do, and FTP's folder.
  const kept = app ? app.kept : specs.filter(f => f === 'implicit!' || !/[!*]|^(name|password|token|root)\b/.test(f))
    .map(f => f.replace(/[?!]/, ''))
  const groups = app ? [source] : source.split('[profile]\n').filter(Boolean).map(block =>
    Object.fromEntries(block.trimEnd().split('\n').map(line => {
      const i = line.indexOf('=')
      return [line.slice(0, i), line.slice(i + 1)]
    })))
  const fields = el('svc-profiles')
  const add = button(t('netAdd'), () => profile({}), 'svc-add')
  const submit = h('button', { type: 'submit', class: 'primary', text: app ? app.submit : t('save') })
  const info = help ? el('svc-help', help) : null
  function update() {
    add.hidden = !!app || fields.childElementCount >= (id === 'mail' ? 1 : 8)
    if (app) submit.hidden = !app.submit
    else submit.textContent = t(fields.childElementCount ? 'save' : 'netDeleteAll')
  }
  function profile(data) {
    const group = h('fieldset', { class: 'svc-profile' })
    if (!app) {
      const remove = button(t('netRemove'), () => {
        group.remove()
        update()
      }, 'remove')
      group.append(h('legend', {}, data.name || t('netNew'), remove))
    }
    for (const spec of specs) {
      const name = spec.replace(/[?!*]/g, ''), check = spec.endsWith('!')
      const secret = ['password', 'token'].includes(name) || spec.includes('*')
      const url = !app && name === 'url', port = !app && name === 'port', server = app?.servers.includes(name)
      const type = check ? 'checkbox' : secret ? 'password' : url ? 'url' : port ? 'number' : 'text'
      const input = h('input', { name, type, value: secret ? '' : data[name] || '', checked: check && data[name] === '1',
        required: !/[?!]/.test(spec), spellcheck: false, autocapitalize: 'off', autocomplete: secret ? 'new-password' : 'off',
        min: port ? 1 : null, max: port ? 65535 : null,
        pattern: url ? 'https://.+' : server ? '[A-Za-z0-9.\\-]+(:[0-9]+)?' : null,
        maxlength: app ? 256 : name === 'name' ? 48 : url ? 320 : secret ? 256 : 128,
        placeholder: examples[name] ?? (server ? 'server.example.com' : spec.includes('?') ? t('netOptional') : '') })
      group.append(h('label', { class: check ? 'check' : '' }, label(id === 'mail' && name === 'host' ? t('netImap') : fieldName(name)), input))
    }
    group.original = groups.indexOf(data)
    const field = name => group.querySelector('input[name="' + name + '"]')
    const stored = (app ? data.stored.map(field) : data.stored === '1'
      ? [field('password') || field('token') || group.querySelector('input[type=password]')] : [])
      .filter(input => input && input.type !== 'checkbox')
    const syncs = stored.map(input => {
      // A needed secret of an app goes only with the whole account.
      const clear = h('input', { type: 'checkbox' })
      if (app ? !input.required : input.name === 'token')
        group.append(h('label', { class: 'check' }, label(input.name === 'token' ? t('netClearToken') : t('netClear', { name: fieldName(input.name) })), clear))
      return same => {
        input.retain = same && !clear.checked && !input.value
        input.placeholder = same && !clear.checked ? '••••••••' : ''
        input.required = !same && !clear.checked
        input.disabled = clear.checked
      }
    })
    if (syncs.length) {
      const sync = () => {
        const same = kept.every(key => {
          const input = field(key)
          if (!input) return true
          return input.type === 'checkbox' ? input.checked === (data[key] === '1') : input.value.trim() === (data[key] || '')
        })
        for (const each of syncs) each(same)
      }
      group.addEventListener('input', sync)
      sync()
    }
    const smtp = !app && group.querySelector('[name=smtp]')
    if (smtp) {
      const sync = () => { smtp.required = group.querySelector('[name=send]').checked }
      group.addEventListener('change', sync)
      sync()
    }
    fields.append(group)
    update()
  }
  for (const group of groups.length ? groups : [{}]) profile(group)
  const lines = group => [...group.querySelectorAll('input[name]')].filter(input => !app || !input.retain)
    .map(input => input.name + '=' + (input.type === 'checkbox' ? Number(input.checked) : input.disabled ? ''
      : input.type === 'password' ? input.value : input.value.trim()))
  return h('form', { class: 'svc-settings', onSubmit(e) {
    e.preventDefault()
    if (app) return save(lines(fields.firstChild).join('\n'))
    const ini = [...fields.children].map(group => {
      const all = lines(group)
      if ([...group.querySelectorAll('input[name]')].some(input => input.retain)) all.push('keep=' + group.original)
      return '[profile]\n' + all.join('\n') + '\n'
    }).join('')
    if (groups.length > fields.childElementCount && !window.confirm(t('netDeleteAsk'))) return
    save(ini)
  } }, info,
  groups.some(group => app ? group.stored.length : group.stored === '1') ? el('svc-help', t('netSecret')) : null,
  fields, el('svc-actions', add, button(t('cancel'), cancel), submit))
}
