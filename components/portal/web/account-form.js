// The form for an account that the device keeps: the profiles of a service, or the one account of
// an app that declares its hosts.
import { h, icon, PATHS } from './dom.js'
import { errorText, t } from './i18n.js'
import { button, el, label } from './service.js'

// A field label from the dictionaries, or the field's own name for a field only an app knows. A
// service may have a word of its own for a field.
export function fieldName(name, id) {
  for (const key of [`netField_${id}_${name}`, 'netField_' + name]) if (t(key) !== key) return t(key)
  return name
}

const LIMIT = 4096 // Bytes of a form, as SETTINGS_BODY in the device.
const PROFILES = 8, PEM_MAX = 3071
const KINDS = ['ca', 'crt', 'key']
const ERRORS = { '-4': 'netDenied', '-6': 'netLimit', '-8': 'accMoved' }
const said = text => Object.assign(Error(text), { text })
export const failText = e => e.text ?? (e.word === 'service' ? t(ERRORS[e.body.code] ?? 'netFailure') : errorText(e))

const utf8 = s => new TextEncoder().encode(s)
function cut(s, most) {
  while (utf8(s).length > most) s = [...s].slice(0, -1).join('')
  return s
}

const readProfiles = source => source.split('[profile]\n').filter(Boolean).map(block =>
  Object.fromEntries(block.trimEnd().split('\n').map(line => {
    const i = line.indexOf('=')
    return [line.slice(0, i), line.slice(i + 1)]
  })))

// The text of a chosen file, or an error that says what is wrong with it.
async function readPem(file, kind) {
  const { name } = file
  if (file.size > PEM_MAX) throw said(t('pemLong', { name }))
  const text = await file.text()
  const has = what => new RegExp(`-----BEGIN (${what})-----[^]+?-----END \\1-----`).test(text)
  if (kind !== 'key') {
    if (!has('CERTIFICATE')) throw said(t('pemNoCert', { name }))
  } else if (/-----BEGIN ENCRYPTED|Proc-Type:.*ENCRYPTED/.test(text)) throw said(t('pemLocked', { name }))
  else if (!has('(?:RSA |EC )?PRIVATE KEY')) throw said(t('pemNoKey', { name }))
  return text
}

// The line for authorized_keys, from what the device calls a key: its place on the card and the end of
// its public half (targets/s3/ssh/key.h).
const LOGIN_LINE = key => `ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAI${key.split(' ')[1]} cardputer`

// The account of a service with what the device keeps. `send(action, rest)` asks the service.
// `run(task)` does one task at a time and says how it went. `done` follows a save and `cancel`
// closes the form.
export async function serviceForm(spec, send, { run, done, cancel }) {
  const { id } = spec, docker = id === 'docker', secret = id === 'github' ? 'token' : 'password'
  const ask = (action, rest = '') => {
    if (utf8(rest).length >= LIMIT) throw said(t('netLimit'))
    return send(action, rest)
  }
  async function saved() {
    // No profile yet.
    try { return await ask('settings') } catch (e) {
      if (e.body?.code !== -2) throw e
      return ''
    }
  }
  const source = await saved()
  let kept = readProfiles(source)
  // Keys of forms that nobody saved go.
  if (id === 'ssh') await ask('tidy')
  const keys = docker ? JSON.parse(await ask('keys')).keys : null

  // Takes one saved profile away at once. Docker's goes with its files.
  async function remove(at) {
    if (docker) return ask('drop', String(at + 1))
    return ask('save', kept.flatMap(({ stored, ...values }, i) => i === at ? [] : ['[profile]\n',
      ...Object.entries(values).map(([key, value]) => `${key}=${value}\n`),
      stored === '1' ? `${secret}=\nkeep=${i}\n` : '']).join(''))
  }

  const form = accountForm({ ...spec, keys, profiles: kept }, {
    cancel,
    drop: (group, name) => window.confirm(t(docker ? 'pemDropAsk' : 'accRemoveAsk', { name })) && run(async () => {
      const at = group.original, { length } = kept
      try {
        await remove(at)
      } catch (e) {
        // Without an answer it may be gone all the same, and asking again would take the next one.
        if (e.status !== 0 && e.status < 500) throw e
        const now = await saved().then(readProfiles).catch(() => null)
        if (now?.length === length) throw e
        if (now?.length !== length - 1) {
          cancel(true)
          throw said(t('accLost'))
        }
      }
      kept = kept.filter((_, i) => i !== at)
      form.removed(group)
    }),
    save: groups => run(async () => {
      await ask('save', groups.map(group => group.ini()).join(''))
      if (docker) {
        kept = groups.map(group => group.values())
        groups.forEach((group, i) => { group.original = i })
        for (const group of groups) for (const kind of KINDS) await group.files.store(kind)
      }
      await done()
    }),
    // A file for a profile that is there goes to the card at once.
    file: (group, kind, text) => ask('key', `${group.original + 1} ${kind}\n${text}`), run,
    // A new login key, or the one in a file. It counts once the profile is saved.
    async login(file) {
      if (file?.size >= LIMIT) throw said(t('sshKeyNo_none'))
      const [, word, value] = /^(key|refused)=(.+)\n$/.exec(await ask('key', file ? await file.text() : 'new')) ?? []
      if (word !== 'key') throw said(t('sshKeyNo_' + (value ?? 'none')))
      return value
    },
  })
  form.kept = () => kept.length
  return form
}

// Docker's three files of one profile. A file for a new profile waits for the profile.
function keyFiles(group, there, { file, run }) {
  const waiting = {}
  const lines = KINDS.map((kind, i) => {
    const title = t('pemKinds')[i], state = h('span')
    const input = h('input', { type: 'file', hidden: true, 'aria-label': title, onChange: () => {
      const picked = input.files[0]
      if (picked) run(async () => {
        const text = await readPem(picked, kind)
        waiting[kind] = { text, name: picked.name }
        try { if (group.original >= 0) await store(kind) } catch (e) {
          delete waiting[kind]
          throw e
        } finally { draw() }
      })
      input.value = ''
    } })
    const pick = button('', () => input.click(), 'btn')
    const drop = h('button', { type: 'button', class: 'ib big', 'aria-label': t('pemDrop', { name: title }), title: t('pemDrop', { name: title }),
      onClick: () => {
        if (waiting[kind]) {
          delete waiting[kind]
          draw()
          pick.focus()
        } else if (window.confirm(t('pemAsk', { name: title }))) run(async () => {
          await file(group, kind, '')
          there[kind] = false
          draw()
          pick.focus()
        })
      } }, icon(PATHS.trash))
    const node = h('div', { class: 'pref-row', role: 'group', 'aria-label': title },
      h('span', { class: 'two-lines grow' }, h('strong', { text: title }), state), drop, pick, input)
    return { node, draw() {
      const next = waiting[kind]
      state.textContent = next ? t('pemPicked', { name: next.name }) : t(there[kind] ? 'pemSaved' : 'pemNone')
      pick.textContent = t(there[kind] || next ? 'pemChange' : 'pemPick')
      pick.setAttribute('aria-label', `${pick.textContent}: ${title}`)
      drop.hidden = !there[kind] && !next
    } }
  })
  function draw() { for (const line of lines) line.draw() }
  async function store(kind) {
    if (!waiting[kind]) return
    try { await file(group, kind, waiting[kind].text) } catch (e) {
      throw said(t('pemFailed', { name: waiting[kind].name }) + ' ' + failText(e))
    }
    delete waiting[kind]
    there[kind] = true
    draw()
  }
  draw()
  return { store, node: [h('h3', { text: t('pem') }), el('pref-group', ...lines.map(line => line.node))] }
}

// The key that an SSH host logs in with. The device makes it or takes it from a file, and gives only
// its public half. `input` has its name, for the profile.
function loginKey(input, { login, run }, changed) {
  const text = h('code', { class: 'key-line', tabindex: '0', 'aria-label': t('sshKeyLine') }), state = h('span')
  const take = file => run(async () => {
    input.value = await login(file)
    changed()
    copy.focus()
  })
  const picker = h('input', { type: 'file', hidden: true, 'aria-label': t('sshKeyFile'), onChange: () => {
    const [file] = picker.files
    if (file) take(file)
    picker.value = ''
  } })
  const make = button(t('sshKeyMake'), () => take(), 'btn'), pick = button(t('sshKeyFile'), () => picker.click(), 'btn')
  const copy = button(t('sshKeyCopy'), () => {
    // The page comes over http, where the browser has no clipboard for scripts.
    getSelection().selectAllChildren(text)
    copy.textContent = t(document.execCommand('copy') ? 'sshKeyCopied' : 'sshKeyCopy')
  }, 'btn')
  const drop = button(t('sshKeyDrop'), () => {
    input.value = ''
    changed()
    make.focus()
  }, 'btn')
  const there = el('key-there', text, h('p', { text: t('sshKeyAdd') }))
  return { node: [h('h3', { text: t('sshKey') }), el('pref-group key-login',
    h('div', { class: 'pref-row', role: 'group', 'aria-label': t('sshKey') }, h('span', { class: 'two-lines grow' }, state), make, pick, copy, drop, picker, input),
    there)], draw(moved) {
    const has = !!input.value && !moved
    input.disabled = moved
    state.textContent = t(moved ? 'sshKeyMoved' : has ? 'sshKeyHas' : 'sshKeyNone')
    text.textContent = has ? LOGIN_LINE(input.value) : ''
    copy.textContent = t('sshKeyCopy')
    there.hidden = copy.hidden = drop.hidden = !has
    make.hidden = pick.hidden = has
  } }
}

// `spec` has the id, the field list `account` as in app.json, `examples` and `help`, and what the
// device keeps without the secrets: `profiles` of a service, with `keys` for Docker's files, or
// with `app` one object of `values`, where `stored` lists the fields that the device keeps to itself.
//
// `app` has the text of `submit`, or none when there is nothing to save, the fields `servers` that
// name a host, and those of them in `kept` that get the account. `on.save` then gets a line for
// each field but the secrets that stay. For a service it gets the groups of the form.
export function accountForm({ id, account = '', examples = {}, help, app, profiles, keys }, on) {
  const specs = ((app ? '' : 'name ') + account).split(' ').filter(Boolean)
  // Fields that keep a stored secret when they stay the same, as same_account() in the device has
  // them: all but the secrets, the switches that say what an account may do, and FTP's folder.
  const kept = app ? app.kept : specs.filter(f => f === 'implicit!' || !/[!*]|^(name|password|token|root|key)\b/.test(f))
    .map(f => f.replace(/[?!]/, ''))
  const single = id === 'mail' || !!app
  const fields = el('acc-profiles')
  const add = button(t('netAdd'), () => profile({}, -1).querySelector('input').focus(), 'btn')
  // The only profile has no heading, so its way out is at the bottom.
  const last = button(t('netRemove'), () => fields.firstChild.leave(), 'btn')
  const submit = h('button', { type: 'submit', class: 'btn primary', text: app ? app.submit : t('save') })
  function update() {
    const all = [...fields.children]
    add.hidden = single || all.length >= PROFILES
    last.hidden = !!app || all.length !== 1 || all[0].original < 0
    submit.hidden = !!app && !app.submit
    for (const group of all) group.head.hidden = !!app || all.length < 2
  }
  function profile(data, original) {
    const group = h('fieldset', { class: 'acc-profile' }), rows = el('pref-group')
    const field = name => group.querySelector('input[name="' + name + '"]')
    const title = () => data.name || t('netNew')
    group.original = original
    const login = id === 'ssh' && !app && h('input', { type: 'hidden', name: 'key', value: data.key || '' })
    group.leave = () => {
      if (group.original >= 0) on.drop(group, title())
      else form.removed(group)
    }
    group.head = el('acc-head', h('h3', { text: title() }),
      h('button', { type: 'button', class: 'btn', text: t('netRemove'), 'aria-label': `${t('netRemove')}: ${title()}`, onClick: group.leave }))
    group.append(group.head, rows)
    for (const spec of specs) {
      const name = spec.replace(/[?!*]/g, ''), check = spec.endsWith('!')
      if (id === 'mail' && name === 'name') continue // There is one mailbox, and its address names it.
      if (login && name === 'key') continue // It has a part of its own below.
      const secret = ['password', 'token'].includes(name) || spec.includes('*')
      const url = !app && name === 'url', port = !app && name === 'port', server = app?.servers.includes(name)
      const type = check ? 'checkbox' : secret ? 'password' : url ? 'url' : port ? 'number' : 'text'
      const input = h('input', { name, type, role: check ? 'switch' : null, value: secret || check ? null : data[name] || '',
        checked: check && data[name] === '1', required: !/[?!]/.test(spec), spellcheck: 'false', autocapitalize: 'off',
        autocomplete: secret ? 'new-password' : 'off', min: port ? '1' : null, max: port ? '65535' : null,
        pattern: url ? 'https://.+' : server ? '[A-Za-z0-9.\\-]+(:[0-9]+)?' : null,
        maxlength: String(app ? 256 : name === 'name' ? 48 : url ? 320 : secret ? 256 : 128) })
      input.hint = examples[name] ?? (server ? 'server.example.com' : !app && name === 'host' ? id + '.example.com'
        : spec.includes('?') ? t('netOptional') : '')
      input.placeholder = input.hint
      rows.append(h('label', { class: 'pref-row' + (check ? '' : ' form-row') },
        label(id === 'mail' && name === 'host' ? t('netImap') : fieldName(name, id)), input))
    }
    const stored = (app ? data.stored.map(field) : data.stored === '1'
      ? [field('password') || field('token') || group.querySelector('input[type=password]')] : [])
      .filter(input => input && input.type !== 'checkbox')
    const syncs = stored.map(input => {
      // A needed secret of an app goes only with the whole account.
      const clear = h('input', { type: 'checkbox', role: 'switch' })
      if (app ? !input.required : input.name === 'token' || login)
        input.closest('label').after(h('label', { class: 'pref-row' }, label(input.name === 'token' ? t('netClearToken') : t('netClear', { name: fieldName(input.name) })), clear))
      return same => {
        input.retain = same && !clear.checked && !input.value
        input.placeholder = same && !clear.checked ? t('accSaved') : ''
        input.required = !same && !clear.checked
        input.disabled = clear.checked
        input.clear = clear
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
    if (login) {
      const key = loginKey(login, on, () => sync()), password = field('password')
      const address = () => field('host').value.trim() + ':' + (field('port').value || '22'), pin = () => field('pin').value.trim()
      const was = { address: address(), pin: pin() }
      const sync = () => {
        // A key stays with its server, which has the old pin or the old address. The device refuses
        // it for a server where both are new.
        key.draw(!!login.value && login.value === data.key && address() !== was.address && pin() !== was.pin)
        const other = !!login.value && !login.disabled
        if (password.clear) {
          // Without a key the password is the only way in.
          password.clear.disabled = !other
          if (!other && password.clear.checked) {
            password.clear.checked = password.disabled = false
            group.dispatchEvent(new Event('input'))
            return
          }
        }
        password.required = !other && !password.retain && !password.disabled
        if (!password.retain) password.placeholder = other ? t('netOptional') : ''
      }
      group.addEventListener('input', sync)
      group.append(...key.node)
      sync()
    }
    const smtp = !app && field('smtp')
    if (smtp) {
      const sync = () => { smtp.required = field('send').checked }
      group.addEventListener('change', sync)
      sync()
    }
    const inputs = () => [...rows.querySelectorAll('input[name]'), ...login ? [login] : []]
    const value = input => input.type === 'checkbox' ? String(Number(input.checked)) : input.disabled ? ''
      : input.type === 'password' ? input.value : input.value.trim()
    group.values = () => {
      const all = Object.fromEntries(inputs().map(input => [input.name, value(input)]))
      return id !== 'mail' ? all
        : { name: data.name && data.name !== data.user ? data.name : cut(all.user, 48), ...all }
    }
    group.lines = () => inputs().filter(input => !input.retain).map(input => `${input.name}=${value(input)}`)
    group.ini = () => '[profile]\n' + Object.entries(group.values()).map(([key, value]) => `${key}=${value}\n`).join('') +
      (inputs().some(input => input.retain) ? `keep=${group.original}\n` : '')
    if (keys) {
      group.files = keyFiles(group, { ...original >= 0 && keys[original] }, on)
      group.append(...group.files.node)
    }
    fields.append(group)
    update()
    return group
  }
  const form = h('form', { class: 'acc-form', onSubmit(e) {
    e.preventDefault()
    const groups = [...fields.children]
    on.save(app ? groups[0].lines().join('\n') : groups)
  } }, fields, help && h('p', { text: help }),
  el('panel-foot', add, last, el('panel-end', button(t('cancel'), () => on.cancel(), 'btn'), submit)))
  form.removed = group => {
    for (const other of fields.children) if (group.original >= 0 && other.original > group.original) other.original--
    group.remove()
    if (!fields.childElementCount) profile({}, -1)
    update()
    fields.querySelector('input').focus()
  }
  const all = app ? [app.values] : profiles
  if (all.length) all.forEach(profile)
  else profile({}, -1)
  return form
}
