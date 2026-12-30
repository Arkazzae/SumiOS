// The saved Wi-Fi networks in Settings. Each change goes to the device at once, apart from the draft
// of the other settings.
import { get, post, request } from './api.js'
import { needCable, overWifi } from './device.js'
import { h } from './dom.js'
import { errorText, t } from './i18n.js'

const button = (text, run, cls = '', props = {}) => h('button', { type: 'button', class: 'btn ' + cls, text, onClick: run, ...props })
const submit = text => h('button', { type: 'submit', class: 'btn primary', text })
const row = (...kids) => h('div', { class: 'pref-row' }, kids)
const formRow = (text, input) => h('label', { class: 'pref-row form-row' }, h('span', { text }), input)
const says = () => h('p', { class: 'msg grow', role: 'status' })
function say(el, text, error = false) {
  el.textContent = text
  el.classList.toggle('error', error)
}

export function makeNetworks(panel) {
  const count = h('span', { class: 'quiet' }), list = h('div', { class: 'pref-group' })
  const message = says(), space = h('div')
  let form = null

  const failed = err => say(message, err.status === 409 && err.word === 'full' ? t('netsFull') : errorText(err), true)
  const add = button(t('netsAdd'), () => {
    const name = h('input', { type: 'text', name: 'ssid', autocomplete: 'off', autocapitalize: 'off', spellcheck: 'false', maxlength: '32' })
    const key = h('input', { type: 'password', name: 'key', autocomplete: 'off', placeholder: t('netsOpen') })
    const wrong = says(), save = submit(t('netsSave')), size = s => new TextEncoder().encode(s).length
    form = h('form', { class: 'pref-group', novalidate: '', onSubmit: async e => {
      e.preventDefault()
      if (save.disabled) return
      if (!name.value || size(name.value) > 32) return say(wrong, t('netsNameBad'), true), name.focus()
      if (key.value && (size(key.value) < 8 || size(key.value) > 63)) return say(wrong, t('netsKeyBad'), true), key.focus()
      const json = { name: name.value, password: key.value }
      key.value = ''
      save.disabled = true
      say(wrong, '')
      try {
        await needCable()
        await post('/api/networks', json)
        close()
        await load()
        if (!add.hidden) add.focus()
      } catch (err) {
        save.disabled = false
        say(wrong, err.status === 409 && err.word === 'full' ? t('netsFull') : errorText(err), true)
        key.focus()
      }
    } }, formRow(t('netsName'), name), formRow(t('netField_password'), key),
    h('div', { class: 'pref-row' }, wrong, button(t('cancel'), () => { close(); add.focus() }), save))
    form.typed = () => name.value || key.value
    space.replaceChildren(form)
    name.focus()
  })
  function close() {
    form = null
    space.replaceChildren(overWifi() ? h('p', { class: 'needs-cable', text: t('e_cable') }) : add)
  }

  async function load() {
    try {
      const { max, networks } = await get('/api/networks')
      say(message, '')
      count.textContent = t('netsCount', { n: networks.length, max })
      list.replaceChildren(...networks.map(n => row(h('strong', { text: n.name }), button(t('netsForget'), async () => {
        if (!window.confirm(t('netsForgetAsk', { name: n.name }))) return
        try {
          await request('DELETE', '/api/networks?id=' + n.id)
          await load()
        } catch (err) {
          if (err.word === 'missing') await load()
          else failed(err)
        }
      }, '', { 'aria-label': t('netsForgetA', { name: n.name }) }))))
      if (!networks.length) list.append(row(h('span', { class: 'quiet', text: t('netsNone') })))
      add.hidden = networks.length >= max
      if (!form) close()
    } catch (err) { failed(err) }
  }
  close()
  panel.append(h('div', { class: 'nets-head' }, h('h3', { text: t('nets') }), count), message, list, space,
    h('p', { text: t('netsHint') }))
  return { load, dirty: () => !!form?.typed() }
}
