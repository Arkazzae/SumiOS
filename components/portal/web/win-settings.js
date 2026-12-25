import { get, post } from './api.js'
import { accountApps } from './device-app.js'
import { iconOf } from './extensions.js'
import { device, onStatus, refresh } from './device.js'
import { h, icon } from './dom.js'
import { errorText, fold, t } from './i18n.js'
import { makeDev } from './win-dev.js'
import { hint as shortcutHint, moveInList, sections, shortcutRows } from './shortcuts.js'
import { makeShortcutSettings } from './shortcut-settings.js'

const url = '/api/settings'

export function makeSettings(body, ctx, first) {
  let base, busy = false, disposed = false, conflict = false, offline = false
  let message = '', problem = ''
  const controls = {}
  const row = (label, control) => h('label', { class: 'pref-row' }, h('span', { text: label }), control)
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
  lang.append(h('option', { value: 'pl', text: 'Polski' }), h('option', { value: 'en', text: 'English' }), h('option', { value: 'ru', text: 'Русский' }))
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
  const keys = h('div', { class: 'key-prefs', hidden: true })
  const dev = h('div', { hidden: true, 'aria-label': t('dev') })
  const accounts = h('div', { class: 'account-panel', hidden: true }, h('div', { class: 'account-list' },
    ...accountApps().map(id => h('button', { type: 'button', onClick: () => ctx.openApp(id, 'settings') },
      h('img', { src: iconOf(id), alt: '', width: 36, height: 36 }),
      h('span', {}, h('strong', { text: t(id) }), h('small', { text: t('net_' + id) })),
      icon('M6 3l5 5-5 5')))))
  let listed = false
  // Without app windows the device lists the accounts itself.
  async function listAccounts() {
    if (listed || accounts.hidden || !base?.accounts) return
    listed = true
    try { (await import('./accounts.js')).makeAccounts(accounts) } catch { listed = false }
  }
  const titles = [...t('prefsTabs'), t('keyTab'), t('netAccounts'), t('dev')]
  const heading = h('h2')
  let developer, editor, visible = true
  function show(index) {
    search.value = ''
    filter()
    heading.textContent = titles[index]
    keys.hidden = index !== panels.length
    accounts.hidden = index !== panels.length + 1
    dev.hidden = index !== panels.length + 2
    actions.hidden = index >= panels.length
    content.hidden = actions.hidden || !base
    if (!keys.hidden) editor ??= makeShortcutSettings(keys)
    listAccounts()
    if (!dev.hidden) developer ??= makeDev(dev)
    developer?.visible(visible && !dev.hidden)
    panels.forEach((panel, i) => {
      panel.hidden = i !== index
    })
    tabs.forEach((tab, i) => tab.setAttribute('aria-pressed', String(i === index)))
    content.scrollTop = 0
  }
  const symbols = [
    'M1 2.5h14v9H1zM8 12v2M5 14h6',
    'M14.5 8a6.5 6.5 0 1 1-13 0 6.5 6.5 0 1 1 13 0M8 4v4l3 2',
    'M1 5a11 11 0 0 1 14 0M3.5 8a7 7 0 0 1 9 0M6 11a3 3 0 0 1 4 0M8 14h.1',
    'M6 6V4a2 2 0 1 0-2 2h8a2 2 0 1 0-2-2v8a2 2 0 1 0 2-2H4a2 2 0 1 0 2 2z',
    'M3 14v-1a5 4 0 0 1 10 0v1M11 5a3 3 0 1 1-6 0 3 3 0 0 1 6 0',
    'M4.5 4L1 8l3.5 4M11.5 4L15 8l-3.5 4M9 2L7 14',
  ]
  const tabs = titles.map((text, i) => h('button', { type: 'button', onClick: () => show(i) }, icon(symbols[i]), text))
  shortcutHint(tabs.at(-1), 'dev', 'dock')
  for (const tab of tabs) {
    tab.addEventListener('keydown', e => {
      if (e.ctrlKey || e.metaKey || e.altKey || e.shiftKey) return
      const there = tabs.filter(tab => !tab.hidden), i = there.indexOf(tab)
      const target = { ArrowRight: i + 1, ArrowDown: i + 1, ArrowLeft: i - 1, ArrowUp: i - 1, Home: 0, End: there.length - 1 }[e.key]
      if (target === undefined) return
      e.preventDefault()
      const next = there.at(target % there.length)
      next.focus()
      show(tabs.indexOf(next))
    })
  }
  const nav = h('div', { class: 'pref-tabs' }, tabs)
  const results = h('div', { class: 'pref-results', hidden: true })
  const search = shortcutHint(h('input', { type: 'search', placeholder: t('prefsSearch'),
    'aria-label': t('prefsSearch'), onInput: filter }), 'prefsSearch', 'settings')
  const system = h('span', { class: 'pref-version' })
  const version = data => { system.textContent = 'SumiOS ' + (data?.version || '') }
  version(device.status)
  const unsubscribe = onStatus(version)
  const sidebar = h('div', { class: 'pref-sidebar' },
    h('label', { class: 'pref-search' }, icon('M11 6.5a4.5 4.5 0 1 1-9 0 4.5 4.5 0 1 1 9 0M10 10l4 4'), search),
    nav, results, system)

  function filter() {
    const raw = search.value.trim(), query = fold(raw)
    results.replaceChildren()
    nav.hidden = !!query
    results.hidden = !query
    if (!query) return
    const add = (i, title, pick) => results.append(h('button', { type: 'button', onClick() {
      show(i)
      if (pick) pick()
      else tabs[i].focus()
    } }, icon(symbols[i]), title))
    titles.forEach((title, i) => {
      if (tabs[i].hidden) return
      if (fold(title).includes(query)) add(i, title)
      for (const item of panels[i]?.querySelectorAll('label:not([hidden])') || []) {
        const label = item.firstChild.textContent
        if (fold(label).includes(query)) add(i, label, () => {
          item.scrollIntoView({ block: 'nearest' })
          const field = item.querySelector('input, select')
          if (field && !field.matches(':disabled')) field.focus({ preventScroll: true })
          else tabs[i].focus()
        })
      }
    })
    if (fold(t('log')).includes(query)) add(titles.length - 1, t('log'), () => dev.querySelector('[type=search]').focus())
    if (sections.some(s => !shortcutRows(s, raw, true).next().done))
      add(panels.length, t('keyTab') + ' · ' + raw, () => editor.filter('', raw))
    if (!results.childElementCount) results.append(h('p', { role: 'status', text: t('prefsNone') }))
    results.scrollTop = 0
  }
  sidebar.addEventListener('keydown', e => {
    if (results.hidden || e.metaKey || e.ctrlKey || e.altKey || e.isComposing) return
    const list = [...results.querySelectorAll('button')]
    if (e.key === 'Escape') {
      search.value = ''
      filter()
      search.focus()
    } else if (e.key === 'Enter' && e.target === search) list[0]?.click()
    else if (e.key === 'ArrowDown' || e.key === 'ArrowUp') moveInList([search, ...list], e.key)
    else return
    e.preventDefault()
  })
  const content = h('fieldset', { class: 'pref-content' }, panels)
  const status = h('div', { role: 'status', class: 'small grow' })
  const save = h('button', { class: 'btn primary', text: t('save'), onClick: () => sync('save') })
  shortcutHint(save, 'save', 'settings')
  const cancel = h('button', { class: 'btn', text: t('cancel'), onClick: () => {
    apply(base)
    if (conflict || offline) sync('load')
    else update()
  } })
  const reload = h('button', { class: 'btn', text: t('prefsReload'), onClick: () => sync(conflict || !base ? 'load' : 'retry') })
  body.classList.add('prefs')
  const actions = h('div', { class: 'pref-actions' }, status, reload, cancel, save)
  body.append(h('div', { class: 'pref-layout' }, sidebar, h('div', { class: 'pref-main' }, heading, content, actions, keys, accounts, dev)))

  function apply(data) {
    base = data
    options(controls.city, data.cities)
    for (const [key, el] of Object.entries(controls)) {
      if (el.type === 'checkbox') el.checked = data[key]
      else el.value = data[key]
    }
    message = problem = ''
    fit(data)
    listAccounts()
  }

  // A device names only the settings it has. A group and a tab without any go too, and without a
  // network the look with the weather, SHELL_WEATHER.
  function fit(data) {
    if (!('wifi' in data)) controls.face.querySelector('[value="7"]')?.remove()
    for (const [key, el] of Object.entries({ ...controls, wifi, vpn })) el.closest('.pref-row').hidden = !(key in data)
    panels.forEach((panel, i) => {
      const groups = [...panel.querySelectorAll('.pref-group')]
      for (const each of groups) each.hidden = !each.querySelector('.pref-row:not([hidden])')
      tabs[i].hidden = groups.every(each => each.hidden)
    })
    const at = tabs.findIndex(tab => tab.getAttribute('aria-pressed') === 'true')
    if (tabs[at]?.hidden) show(0)
  }

  function changes() {
    const patch = {}
    if (base) for (const [key, el] of Object.entries(controls)) {
      if (!(key in base)) continue
      const value = el.type === 'checkbox' ? el.checked : key === 'language' ? el.value : Number(el.value)
      if (base[key] !== value) patch[key] = value
    }
    return patch
  }

  function update() {
    const dirty = Object.keys(changes()).length > 0
    const never = controls.screen_off.value === '4'
    limit.hidden = !never || controls.always_on.closest('.pref-row').hidden
    controls.always_on.disabled = never
    controls.screen_off.options[4].disabled = controls.always_on.checked
    for (const el of [controls.brightness, controls.volume]) el.nextSibling.textContent = el.value
    content.disabled = busy || !base
    content.hidden = actions.hidden || !base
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

  function open(tab) {
    show(tab === 'dev' ? panels.length + 2 : tab?.section ? panels.length : tab?.panel ?? 0)
    if (tab?.section) editor.filter(tab.section, tab.search)
  }
  open(first)
  sync('load')
  const timer = setInterval(() => sync('poll'), 15000)
  return {
    open,
    dirty: () => base && Object.keys(changes()).length > 0,
    commands: {
      save: () => { if (!actions.hidden) save.click() },
      prefsSearch: () => { search.focus(); search.select() },
    },
    active(on, shown) {
      visible = shown
      developer?.visible(shown && !dev.hidden)
    },
    dispose() {
      disposed = true
      unsubscribe()
      clearInterval(timer)
      developer?.visible(false)
    },
  }
}
