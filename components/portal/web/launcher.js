// Installed applications come from the Cardputer's launcher, even when the Store is offline.
import { get } from './api.js'
import { onCardChange } from './device.js'
import { h, icon, PATHS } from './dom.js'
import { fold, locale, t } from './i18n.js'
import { deviceIcon, hasWebApp, launchDeviceApp } from './device-app.js'
import { iconOf } from './extensions.js'

const appIcon = app => app.web
  ? h('img', { src: iconOf(app.id), width: 76, height: 76, alt: '' })
  : deviceIcon(app, 'app-icon')

export function makeLauncher({ apps, openApp, close, menu }) {
  const web = apps.map(({ id }) => ({ id, name: t(id), web: true }))
  const order = new Intl.Collator(locale(), { numeric: true })
  let installed = [], generation = 0, pending = false, loading = false
  const input = h('input', { type: 'search', 'aria-label': t('launcherSearch'), placeholder: t('launcherSearch'),
    autocomplete: 'off', autocapitalize: 'off', spellcheck: 'false', onInput: draw })
  const search = h('label', { class: 'launcher-search' }, icon('M11 10l4 4M12 6.5a5 5 0 1 1-10 0 5 5 0 0 1 10 0'), input)
  const exit = h('button', { type: 'button', class: 'ib big', 'aria-label': t('close'), onClick: close },
    icon(PATHS.close, { box: 14, size: 18 }))
  const status = h('div', { class: 'launcher-status', role: 'status' })
  const retry = h('button', { type: 'button', class: 'btn', text: t('prefsReload'), hidden: true, onClick: load })
  const list = h('div', { class: 'launcher-list' })
  const root = h('section', { class: 'launcher', 'aria-label': t('launcher'), hidden: true },
    h('div', { class: 'launcher-bar' }, search, exit), h('div', { class: 'launcher-message' }, status, retry), list)

  function draw() {
    const query = fold(input.value.trim())
    list.replaceChildren()
    for (const [title, group] of [['launcherDevice', installed], ['launcherWeb', web]]) {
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
        appIcon(app), h('span', { class: 'app-name', text: app.name })))
      }
      list.append(h('section', { 'aria-label': t(title) }, h('h2', { text: t(title) }), grid))
    }
    if (!loading && !pending && retry.hidden)
      status.textContent = !list.childElementCount ? t('launcherNone') : !installed.length ? t('launcherEmpty') : ''
  }

  function problem(message) {
    status.textContent = t(message)
    retry.hidden = false
  }
  async function load() {
    if (pending || root.hidden) return
    const ticket = ++generation
    retry.hidden = true
    loading = true
    status.textContent = t('launcherLoading')
    const found = new Map()
    try {
      let offset = 0
      do {
        const page = await get('/api/apps?offset=' + offset)
        if (generation !== ticket) return
        for (const app of page.apps) found.set(app.id, app)
        if (!page.next) break
        if (!Number.isInteger(page.next) || page.next <= offset || page.next > 200) throw Error('offset')
        offset = page.next
      } while (true)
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
      try {
        await launchDeviceApp(app.id)
      } catch (e) {
        if (ticket === generation) problem(e.status === 503 ? 'launcherBusy' : 'launcherFailed')
        return
      } finally { if (ticket === generation) pending = false }
      if (ticket !== generation) return
    }
    close()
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
  root.addEventListener('click', e => {
    if (e.target === root || e.target === list) close()
  })
  const off = onCardChange(folder => { if (!folder || folder.startsWith('/apps')) load() })
  return {
    root,
    show(on) {
      root.hidden = !on
      generation++
      pending = false
      if (!on) {
        list.replaceChildren()
        return
      }
      input.value = ''
      installed = []
      load()
      draw()
      input.focus({ preventScroll: true })
    },
    dispose() { generation++; off() },
  }
}
