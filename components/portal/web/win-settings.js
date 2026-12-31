import { get, post } from './api.js'
import { device, onStatus, refresh } from './device.js'
import { h, icon } from './dom.js'
import { LANGUAGES, errorText, fold, t } from './i18n.js'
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
  lang.append(...Object.entries(LANGUAGES).map(([value, { name }]) => h('option', { value, text: name })))
  const wifi = h('span'), vpn = h('span'), vpnHint = hint('prefsNetwork')
  const nets = h('div', { class: 'nets', hidden: true })
  const panels = [
    h('div', {}, group(
      row(t('prefsLight'), slider('brightness', 1)),
      row(t('prefsVolume'), slider('volume', 0))),
    group(
      row(t('prefsFace'), select('face', t('prefsFaces'))),
      row(t('prefsIcons'), select('icon_style', t('prefsStyles'))),
      row(t('prefsOff'), select('screen_off', [...t('prefsTimes'), t('prefsNever')])),
      row('Always On', toggle('always_on'))), limit),
    h('div', {}, group(
      row(t('prefs24'), toggle('clock_24')),
      row(t('prefsAuto'), toggle('automatic')),
      row(t('prefsCity'), select('city', []))),
    group(row(t('prefsLang'), lang)), hint('prefsLangHint')),
    h('div', {}, nets, group(row('Bluetooth', toggle('bluetooth'))), group(row('Wi-Fi', wifi), row('VPN', vpn)), vpnHint),
  ]
  const keys = h('div', { class: 'key-prefs', hidden: true })
  const dev = h('div', { hidden: true, 'aria-label': t('dev') })
  // The look belongs to this browser, so its panel saves at once and apart from the device.
  const looks = h('div', { class: 'look-panel', hidden: true })
  const accounts = h('div', { class: 'account-panel', hidden: true })
  // Panels that keep their own state. Their code comes when they are first needed.
  const makers = {
    accounts: async () => (await import('./accounts.js')).makeAccounts(accounts),
    networks: async () => (await import('./networks.js')).makeNetworks(nets),
    look: async () => (await import('./look-settings.js')).makeLook(looks),
  }
  const making = {}, made = {}
  async function load(name) {
    try {
      made[name] = await (making[name] ??= makers[name]())
      if (!disposed) made[name].load()
    } catch { delete making[name] }
  }
  const LOOK = panels.length, KEYS = LOOK + 1, ACCOUNTS = LOOK + 2, DEV = LOOK + 3
  const titles = [...t('prefsTabs'), t('look'), t('keyTab'), t('netAccounts'), t('dev')]
  const heading = h('h2', { tabindex: '-1' })
  let developer, editor, visible = true, shown = 0
  // What depends on the device's settings too, which come after the window.
  function arrange() {
    // A panel with nothing to save goes without the buttons.
    actions.hidden = shown >= panels.length || (!!base && !panels[shown].querySelector(':scope > .pref-group:not([hidden])'))
    content.hidden = shown >= panels.length || !base
    if (shown === 2 && base?.networks) load('networks')
  }
  function show(index) {
    shown = index
    search.value = ''
    filter()
    heading.textContent = titles[index]
    looks.hidden = index !== LOOK
    keys.hidden = index !== KEYS
    accounts.hidden = index !== ACCOUNTS
    dev.hidden = index !== DEV
    arrange()
    if (!looks.hidden) load('look')
    if (!keys.hidden) editor ??= makeShortcutSettings(keys)
    if (!accounts.hidden) load('accounts')
    if (!dev.hidden) developer ??= makeDev(dev)
    developer?.visible(visible && !dev.hidden)
    panels.forEach((panel, i) => {
      panel.hidden = i !== index
    })
    tabs.forEach((tab, i) => tab.setAttribute('aria-pressed', String(i === index)))
    content.scrollTop = 0
  }
  // On a phone the tabs are above the panel, so a chosen one brings its panel into sight.
  function pick(index) {
    show(index)
    if (getComputedStyle(layout).flexDirection !== 'column') return false
    main.scrollIntoView({ block: 'start' })
    heading.focus({ preventScroll: true })
    return true
  }
  const symbols = [
    'M1 2.5h14v9H1zM8 12v2M5 14h6',
    'M14.5 8a6.5 6.5 0 1 1-13 0 6.5 6.5 0 1 1 13 0M8 4v4l3 2',
    'M1 5a11 11 0 0 1 14 0M3.5 8a7 7 0 0 1 9 0M6 11a3 3 0 0 1 4 0M8 14h.1',
    'M13.5 9.5c0-4-2.5-7.5-6-7.5a6 6 0 1 0 0 12c1.5 0 1.5-1 1-1.7-.6-1 .2-1.8 1.2-1.8h2c1 0 1.8-.4 1.8-1zM5 6.5h.1M8.2 4.8h.1M4.5 9.6h.1',
    'M6 6V4a2 2 0 1 0-2 2h8a2 2 0 1 0-2-2v8a2 2 0 1 0 2-2H4a2 2 0 1 0 2 2z',
    'M9.5 6.5a3.5 3.5 0 1 1-7 0 3.5 3.5 0 0 1 7 0M8.5 9l5 5M11.5 12l1.5-1.5',
    'M4.5 4L1 8l3.5 4M11.5 4L15 8l-3.5 4M9 2L7 14',
  ]
  const tabs = titles.map((text, i) => h('button', { type: 'button', onClick: () => pick(i) }, icon(symbols[i]), text))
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
    const add = (i, title, then) => results.append(h('button', { type: 'button', onClick() {
      const moved = pick(i)
      if (then) then()
      else if (!moved) tabs[i].focus()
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
    if (fold(t('log')).includes(query)) add(DEV, t('log'), () => dev.querySelector('[type=search]').focus())
    if (sections.some(s => !shortcutRows(s, raw, true).next().done))
      add(KEYS, t('keyTab') + ' · ' + raw, () => editor.filter('', raw))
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
  const top = h('div', { class: 'pref-head' }, heading)
  const main = h('div', { class: 'pref-main' }, top, content, actions, looks, keys, accounts, dev)
  const layout = h('div', { class: 'pref-layout' }, sidebar, main)
  body.append(layout)
  ctx.frame({ bar: top, side: sidebar })

  function apply(data) {
    base = data
    options(controls.city, data.cities)
    for (const [key, el] of Object.entries(controls)) {
      if (el.type === 'checkbox') el.checked = data[key]
      else el.value = data[key]
    }
    message = problem = ''
    fit(data)
  }

  // A device names only the settings it has. A group and a tab without any go too, and without a
  // network the look with the weather, SHELL_WEATHER.
  function fit(data) {
    if (!('wifi' in data)) controls.face.querySelector('[value="7"]')?.remove()
    for (const [key, el] of Object.entries({ ...controls, wifi, vpn })) el.closest('.pref-row').hidden = !(key in data)
    vpnHint.hidden = !('vpn' in data)
    nets.hidden = !data.networks
    panels.forEach((panel, i) => {
      const groups = [...panel.querySelectorAll(':scope > .pref-group')]
      for (const each of groups) each.hidden = !each.querySelector('.pref-row:not([hidden])')
      tabs[i].hidden = groups.every(each => each.hidden) && !(i === 2 && data.networks)
    })
    if (tabs[shown].hidden) show(0)
    else arrange()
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
    for (const el of [controls.brightness, controls.volume]) {
      el.nextSibling.textContent = el.value
      el.style.setProperty('--part', (el.value - el.min) / (el.max - el.min) * 100 + '%')
    }
    content.disabled = busy || !base
    content.hidden = shown >= panels.length || !base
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
      const data = mode === 'save' ? await post(url, { version: base.version, ...changes() }) : await get(url, poll)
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
    show(tab === 'dev' ? DEV : tab?.section ? KEYS : tab?.panel === 'look' ? LOOK : tab?.panel ?? 0)
    if (tab?.section) editor.filter(tab.section, tab.search)
  }
  open(first)
  sync('load')
  const timer = setInterval(() => sync('poll'), 15000)
  return {
    open,
    dirty: () => (base && Object.keys(changes()).length > 0) || Object.values(made).some(panel => panel.dirty?.()),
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
      made.look?.dispose()
    },
  }
}
