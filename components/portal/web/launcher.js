// The applications: the windows of this desktop, and what the Cardputer's launcher lists, which
// comes from the device even when the Store is offline.
import { onCardChange } from './device.js'
import { h } from './dom.js'
import { fold, locale, t } from './i18n.js'
import { colourIcons, deviceApps, deviceIcon, hasWebApp, launchDeviceApp } from './device-app.js'
import { iconOf } from './extensions.js'

const appIcon = (app, icons) => app.web
  ? h('img', { src: iconOf(app.id), width: 52, height: 52, alt: '' })
  : deviceIcon(app, 'app-icon', icons[app.id])

export function makeLauncher({ apps, openApp, popups, menu }) {
  const web = apps().map(({ id }) => ({ id, name: t(id), web: true }))
  const order = new Intl.Collator(locale(), { numeric: true })
  let installed = [], icons = {}, generation = 0, pending = false, loading = false, device = false, open = false
  const input = h('input', { type: 'search', 'aria-label': t('launcherSearch'), placeholder: t('launcherSearch'),
    autocomplete: 'off', autocapitalize: 'off', spellcheck: 'false', onInput: draw })
  const tabs = [['launcherWeb', false], ['launcherDevice', true]].map(([key, there]) =>
    h('button', { type: 'button', text: t(key), 'aria-pressed': String(there === device), onClick: () => turn(there) }))
  const status = h('div', { class: 'launcher-status', role: 'status' })
  const retry = h('button', { type: 'button', class: 'btn', text: t('prefsReload'), hidden: true, onClick: load })
  const message = h('div', { class: 'launcher-message', hidden: true }, status, retry)
  const list = h('div', { class: 'launcher-list' })
  const root = h('section', { class: 'launcher', role: 'dialog', 'aria-label': t('launcher') },
    h('div', { class: 'launcher-bar' }, h('div', { class: 'segments', role: 'group', 'aria-label': t('launcher') }, tabs), input), message, list)

  function turn(there) {
    device = there
    tabs.forEach((tab, i) => tab.setAttribute('aria-pressed', String(!!i === there)))
    draw()
    input.focus({ preventScroll: true })
  }

  function draw() {
    const query = fold(input.value.trim())
    list.replaceChildren()
    // What was typed is looked for in both places, and each then says where it is.
    for (const [title, group, there] of [['launcherWeb', web, false], ['launcherDevice', installed, true]]) {
      if (!query && there !== device) continue
      const matches = group.filter(a => fold(a.name + ' ' + a.id).includes(query))
      if (!matches.length) continue
      const grid = h('div', { class: 'launcher-grid' })
      for (const app of matches) {
        const run = () => launch(app)
        grid.append(h('button', { type: 'button', class: 'app-tile', title: app.name, onClick: run,
          'data-device': app.web ? null : app.id, onContextmenu: e => {
            const twin = hasWebApp(app.id) && (app.web ? installed : web).find(a => a.id === app.id)
            if (!twin) return menu(e, [{ text: t('menuOpen'), run }])
            const local = app.web ? app : twin, remote = app.web ? twin : app
            menu(e, [
              { text: t('openWeb'), run: () => launch(local) },
              { text: t('shopRun'), run: () => launch(remote) },
            ])
          } },
        appIcon(app, icons), h('span', { class: 'app-name', text: app.name })))
      }
      list.append(h('section', { 'aria-label': t(title) }, query ? h('h2', { text: t(title) }) : null, grid))
    }
    if (!loading && !pending && retry.hidden)
      status.textContent = list.childElementCount ? '' : t(!query && device ? 'launcherEmpty' : 'launcherNone')
    // What the device says matters only where its apps are.
    message.hidden = !status.textContent || !pending && !device && !!list.childElementCount
  }

  function problem(key) {
    status.textContent = t(key)
    retry.hidden = key === 'launcherPortal'
    draw()
  }
  async function load() {
    if (pending || !open) return
    const ticket = ++generation
    retry.hidden = true
    loading = true
    status.textContent = t('launcherLoading')
    try {
      const [found, drawn] = await Promise.all([deviceApps(), colourIcons()])
      if (generation !== ticket) return
      icons = drawn
      installed = [...found.values()].sort((a, b) => order.compare(a.name, b.name))
    } catch (e) {
      if (ticket === generation) problem(e.status === 503 ? 'launcherBusy' : 'launcherError')
    }
    if (ticket === generation) { loading = false; draw() }
  }
  async function launch(app) {
    if (pending) return
    if (!app.web) {
      const ticket = ++generation
      pending = true
      loading = false
      retry.hidden = true
      status.textContent = t('launcherOpening', { name: app.name })
      message.hidden = false
      try {
        await launchDeviceApp(app.id)
      } catch (e) {
        if (ticket === generation)
          problem(e.word === 'portal' ? 'launcherPortal' : e.status === 503 ? 'launcherBusy' : 'launcherFailed')
        return
      } finally { if (ticket === generation) pending = false }
      if (ticket !== generation) return
    }
    popups.close(false)
    if (app.web) openApp(app.id)
    else openApp('screen', 'resume')
  }

  root.addEventListener('keydown', e => {
    if (e.ctrlKey || e.metaKey || e.altKey || e.shiftKey) return
    const tiles = [...list.querySelectorAll('.app-tile')]
    if (!tiles.length) return
    const i = tiles.indexOf(e.target)
    if (e.target === input && e.key === 'Enter' && !e.isComposing) {
      e.preventDefault()
      return tiles[0].click()
    }
    if (i < 0 && (e.target !== input || e.key !== 'ArrowDown')) return
    const columns = getComputedStyle(tiles[0].parentNode).gridTemplateColumns.split(' ').length
    const step = { ArrowRight: 1, ArrowLeft: -1, ArrowDown: columns, ArrowUp: -columns }[e.key]
    if (!step) return
    e.preventDefault()
    if (i < 0) tiles[0].focus()
    else if (i + step < 0) input.focus()
    else tiles[Math.min(tiles.length - 1, i + step)].focus()
  })
  const off = onCardChange(folder => { if (!folder || folder.startsWith('/apps')) load() })
  return {
    toggle(button) {
      open = popups.toggle(root, { button, closed: () => {
        open = false
        generation++
        pending = false
        list.replaceChildren()
      } })
      if (!open) return
      input.value = ''
      status.textContent = ''
      installed = []
      turn(false)
      load()
    },
    dispose() { generation++; off() },
  }
}
