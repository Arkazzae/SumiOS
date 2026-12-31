// The search over the desktop: apps, the apps of the Cardputer and what is on the card by name,
// and the text of notes. Only the field shows until something is typed.
import { list, text } from './api.js'
import { colourIcons, deviceApps, deviceIcon, launchDeviceApp } from './device-app.js'
import { onCardChange } from './device.js'
import { h, icon } from './dom.js'
import { iconOf } from './extensions.js'
import { fold, t } from './i18n.js'

// Folders whose files belong to a window, and the endings it opens.
const KINDS = [
  ['/notes', 'notes', /\.txt$/i], ['/drawings', 'paint', /\.bmp$/i], ['/books', 'reader', /\.(epub|txt)$/i],
  ['/flashcards', 'flashcards', /\.tsv$/i], ['/music', 'music', null],
]
const READ = 40 // How many of the newest notes are read for their text.
const FRESH = 60000 // The Cardputer may change its card too, so an older list is read again.
const SHOWN = 9

export function makeSearch({ apps, openApp, popups }) {
  let found = null, at = 0, hits = []
  const texts = new Map() // The text of a note by its path and time, so that it is read once.
  const input = h('input', { type: 'search', 'aria-label': t('search'), placeholder: t('searchHint'), role: 'combobox',
    'aria-expanded': 'false', 'aria-controls': 'hits', autocomplete: 'off', autocapitalize: 'off', spellcheck: 'false', onInput: draw })
  const results = h('div', { class: 'hits', id: 'hits', role: 'listbox', 'aria-label': t('search'), hidden: true })
  const box = h('div', { class: 'finder', role: 'dialog', 'aria-label': t('search') },
    h('label', {}, icon('M7 2.8a4.2 4.2 0 1 0 0 8.4 4.2 4.2 0 0 0 0-8.4zM10.2 10.2l3.3 3.3', { size: 22, stroke: 1.5 }), input), results)

  // The card is read when the search first opens and after something on it changed.
  async function read() {
    const now = found = { files: [], device: [], icons: {}, since: Date.now() }
    const fresh = () => found === now
    Promise.all([deviceApps(), colourIcons()]).then(([all, icons]) => {
      Object.assign(now, { device: [...all.values()], icons })
      if (fresh()) draw()
    }, () => {})
    for (const [folder, app, ending] of KINDS) {
      let entries = []
      try { ({ entries } = await list(folder)) } catch {}
      if (!fresh()) return
      for (const e of entries.sort((a, b) => b.time - a.time)) {
        if (ending ? e.dir || !ending.test(e.name) : !e.dir) continue
        now.files.push({ app, folder, path: folder + '/' + e.name, name: ending ? e.name.replace(ending, '') : e.name,
          size: e.size, key: e.name + e.time })
      }
      draw()
    }
    for (const note of now.files.filter(f => f.app === 'notes' && f.size <= 32768).slice(0, READ)) {
      try {
        if (!texts.has(note.key)) texts.set(note.key, await text(note.path))
        note.text = texts.get(note.key)
      } catch {}
      if (!fresh()) return
    }
    draw()
  }
  const forget = onCardChange(() => {
    found = null
    if (popups.open === box) read()
  })

  function find(query) {
    const has = s => fold(s).includes(query)
    // An app also answers to its ID, which is its English name.
    const named = (id, name) => has(name) || id.startsWith(query)
    // A name that starts with what was typed comes first.
    const first = (a, b) => fold(b.title).startsWith(query) - fold(a.title).startsWith(query)
    const own = apps().filter(({ id }) => named(id, t(id))).map(({ id }) => ({ title: t(id), about: t('searchApp'),
      icon: () => h('img', { src: iconOf(id), alt: '', width: 32, height: 32 }), run: () => openApp(id) })).sort(first)
    const files = (found?.files ?? []).filter(f => has(f.name) || f.text && has(f.text)).map(f => ({ title: f.name,
      about: !has(f.name) ? f.text.split('\n').find(has)?.replace(/^- \[.\] /, '').trim() || t(f.app) : t(f.app),
      icon: () => h('img', { src: iconOf(f.app), alt: '', width: 32, height: 32 }),
      run: () => openApp(f.app, f.path) })).sort(first)
    const device = (found?.device ?? []).filter(a => named(a.id, a.name)).map(a => ({ title: a.name, about: t('launcherDevice'),
      icon: () => deviceIcon(a, 'hit-icon', found?.icons[a.id]), run: async () => {
        try {
          await launchDeviceApp(a.id)
          openApp('screen', 'resume')
        } catch { openApp('launcher') }
      } })).sort(first)
    return [...own, ...files, ...device].slice(0, SHOWN)
  }

  function mark(i) {
    results.children[at]?.setAttribute('aria-selected', 'false')
    at = i
    const el = results.children[at]
    if (!hits.length || !el) return input.removeAttribute('aria-activedescendant')
    el.setAttribute('aria-selected', 'true')
    el.scrollIntoView({ block: 'nearest' })
    input.setAttribute('aria-activedescendant', el.id)
  }
  function draw() {
    const typed = input.value.trim(), kept = hits[at]?.title
    hits = typed ? find(fold(typed)) : []
    results.hidden = !typed
    input.setAttribute('aria-expanded', String(!!typed))
    results.replaceChildren(...hits.map((hit, i) => h('div', { class: 'hit', id: 'hit-' + i, role: 'option', 'aria-selected': 'false',
      onClick: () => choose(i), onPointermove: () => { if (at !== i) mark(i) } },
    hit.icon(), h('span', { class: 'two-lines' }, h('strong', { text: hit.title }), h('span', { text: hit.about })))))
    if (typed && !hits.length) results.append(h('p', { class: 'empty', role: 'status', text: t('searchNone', { query: typed }) }))
    // What comes from the card later must not move the choice that is already made.
    mark(Math.max(0, hits.findIndex(hit => hit.title === kept && at > 0)))
  }
  function choose(i) {
    const hit = hits[i]
    if (!hit) return
    popups.close(false)
    hit.run()
  }
  input.addEventListener('keydown', e => {
    if (e.isComposing || e.altKey || e.ctrlKey || e.metaKey) return
    if (e.key === 'Enter') choose(at)
    else if (e.key === 'ArrowDown' || e.key === 'ArrowUp') {
      if (hits.length) mark((at + (e.key === 'ArrowDown' ? 1 : hits.length - 1)) % hits.length)
    } else return
    e.preventDefault()
  })

  return {
    toggle(button) {
      if (!popups.toggle(box, { button })) return
      input.value = ''
      at = 0
      draw()
      input.focus()
      if (!found || Date.now() - found.since > FRESH) read()
    },
    dispose() { found = null; forget() },
  }
}
