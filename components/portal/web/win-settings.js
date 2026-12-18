import { get, post } from './api.js'
import { refresh } from './device.js'
import { h } from './dom.js'
import { errorText, t } from './i18n.js'

const url = '/api/settings'

export function makeSettings(body) {
  let base, busy = false, disposed = false, conflict = false, offline = false
  let message = '', problem = ''
  const controls = {}
  const row = (label, control) => h('label', { class: 'pref-row' }, label, control)
  function input(name, props, tag = 'input') {
    return controls[name] = h(tag, { name, ...props, onInput: () => {
      message = problem = ''
      update()
    } })
  }
  function options(el, items) {
    el.replaceChildren(...items.map((text, i) => h('option', { value: i, text })))
  }
  function select(name, items) {
    const el = input(name, {}, 'select')
    options(el, items)
    return el
  }
  function slider(name, min) {
    return h('span', { class: 'pref-range' }, input(name, { type: 'range', min, max: 10 }), h('span'))
  }
  const toggle = name => input(name, { type: 'checkbox', role: 'switch' })
  const hint = key => h('p', { class: 'quiet small', text: t(key) })
  const group = (...rows) => h('div', { class: 'pref-group' }, rows)
  const limit = hint('prefsLimit')
  const lang = input('language', {}, 'select')
  lang.append(h('option', { value: 'pl', text: 'Polski' }), h('option', { value: 'en', text: 'English' }))
  const wifi = h('span'), vpn = h('span')
  const panels = [
    h('div', {}, group(
      row(t('prefsLight'), slider('brightness', 1)),
      row(t('prefsVolume'), slider('volume', 0))),
    group(
      row(t('prefsFace'), select('face', t('prefsFaces'))),
      row(t('prefsIcons'), select('icon_style', t('prefsStyles'))),
      row(t('prefsOff'), select('screen_off', ['30 s', '1 min', '2 min', '5 min', t('prefsNever')])),
      row('Always On', toggle('always_on'))), limit),
    h('div', {}, group(
      row(t('prefs24'), toggle('clock_24')),
      row(t('prefsAuto'), toggle('automatic')),
      row(t('prefsCity'), select('city', []))),
    group(row(t('prefsLang'), lang)), hint('prefsLangHint')),
    h('div', {}, group(row('Bluetooth', toggle('bluetooth'))),
      group(row('Wi-Fi', wifi), row('VPN', vpn)), hint('prefsNetwork')),
  ]
  function show(index) {
    panels.forEach((panel, i) => {
      panel.hidden = i !== index
      tabs[i].setAttribute('aria-pressed', String(i === index))
    })
    content.scrollTop = 0
  }
  const tabs = t('prefsTabs').map((text, i) => h('button', { text, onClick: () => show(i) }))
  const content = h('fieldset', { class: 'pref-content' }, panels)
  const status = h('div', { role: 'status', class: 'small grow' })
  const save = h('button', { class: 'btn primary', text: t('save'), onClick: () => sync('save') })
  const cancel = h('button', { class: 'btn', text: t('cancel'), onClick: () => {
    apply(base)
    if (conflict || offline) sync('load')
    else update()
  } })
  const reload = h('button', { class: 'btn', text: t('prefsReload'), onClick: () => sync(conflict || !base ? 'load' : 'retry') })
  body.classList.add('prefs')
  body.append(h('div', { class: 'pref-tabs' }, tabs), content,
    h('div', { class: 'pref-actions' }, status, reload, cancel, save))

  function apply(data) {
    base = data
    options(controls.city, data.cities)
    for (const [key, el] of Object.entries(controls)) {
      if (el.type === 'checkbox') el.checked = data[key]
      else el.value = data[key]
    }
    message = problem = ''
  }

  function changes() {
    const patch = {}
    if (base) for (const [key, el] of Object.entries(controls)) {
      const value = el.type === 'checkbox' ? el.checked : key === 'language' ? el.value : Number(el.value)
      if (base[key] !== value) patch[key] = value
    }
    return patch
  }

  function update() {
    const dirty = Object.keys(changes()).length > 0
    const never = controls.screen_off.value === '4'
    limit.hidden = !never
    controls.always_on.disabled = never
    controls.screen_off.options[4].disabled = controls.always_on.checked
    for (const el of [controls.brightness, controls.volume]) el.nextSibling.textContent = el.value
    content.disabled = busy || !base
    content.hidden = !base
    save.disabled = busy || !dirty || conflict || offline
    cancel.disabled = busy || !dirty
    reload.hidden = !conflict && !!base && !offline && !problem
    reload.disabled = busy
    status.dataset.error = !!(offline || conflict || problem)
    status.textContent = busy ? message : offline ? t('e_offline') : conflict ? t('prefsConflict')
      : problem || message || t(dirty ? 'unsaved' : 'prefsReady')
  }

  // A background read must never replace a draft, even if editing began mid-request.
  let reading = false, generation = 0
  async function sync(mode) {
    const poll = mode === 'poll'
    const preserve = poll || mode === 'retry'
    if (disposed || busy || (poll && (reading || document.hidden || body.closest('[hidden]')))) return
    const id = ++generation
    if (poll) reading = true
    else {
      busy = true
      message = t(mode === 'save' ? 'saving' : 'loading')
      update()
    }
    try {
      const data = mode === 'save' ? await post(url, { version: base.version, ...changes() }) : await get(url)
      if (id !== generation || disposed) return
      offline = false
      wifi.textContent = t(data.wifi ? 'prefsOn' : 'prefsDisabled')
      vpn.textContent = t(data.vpn === 'portal' ? 'prefsPaused' : 'prefsVpn')
      message = problem = ''
      conflict = preserve && !!base && base.version !== data.version && !!Object.keys(changes()).length
      if (!preserve || !base || (!conflict && base.version !== data.version)) apply(data)
      if (mode === 'save') {
        message = t('saved')
        refresh()
      }
    } catch (e) {
      if (id !== generation || disposed) return
      offline = e.status === 0
      if (e.status === 409) conflict = true
      message = ''
      problem = offline ? '' : e.status === 400 ? t('prefsFailed') : errorText(e)
    } finally {
      if (poll) reading = false
      if (id === generation && !disposed) {
        busy = false
        update()
      }
    }
  }

  show(0)
  sync('load')
  const timer = setInterval(() => sync('poll'), 15000)
  return { dispose() { disposed = true; clearInterval(timer) } }
}
