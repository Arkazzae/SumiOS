// What the windows of single apps share: the folder of an app, the question before a deletion and
// the items of the menu.
import { list, request, q } from './api.js'
import { runOnDevice } from './device-app.js'
import { h, icon } from './dom.js'
import { t } from './i18n.js'

// The files of a folder. An app makes its folder with the first file, so a missing one is empty.
export async function files(path) {
  try {
    const all = await list(path)
    return { ...all, entries: all.entries.filter(e => !e.dir && !e.name.startsWith('.')) }
  } catch (e) {
    if (e.word !== 'missing') throw e
    return { entries: [], missing: true, free: 0, total: 0 }
  }
}
export async function makeFolder(path) {
  try { await request('POST', '/api/folder?path=' + q(path)) } catch (e) { if (e.word !== 'exists') throw e }
}

// A bar with a question. `ask` resolves to true or false, and Esc is no.
export function makeAsk() {
  const bar = h('div', { class: 'ask', role: 'alertdialog', 'aria-labelledby': 'app-ask', hidden: true })
  let answer = () => {}
  const ask = (question, yes) => new Promise(done => {
    answer(false)
    const from = document.activeElement
    answer = value => {
      answer = () => {}
      bar.hidden = true
      if (!value && from?.isConnected) from.focus({ preventScroll: true })
      done(value)
    }
    const no = h('button', { type: 'button', class: 'btn', text: t('no'), onClick: () => answer(false) })
    bar.replaceChildren(h('p', { id: 'app-ask', text: question }), no,
      h('button', { type: 'button', class: 'btn danger', text: yes, onClick: () => answer(true) }))
    bar.hidden = false
    no.focus()
  })
  bar.addEventListener('keydown', e => {
    if (e.key !== 'Escape') return
    e.preventDefault()
    answer(false)
  })
  return { bar, ask, close: () => answer(false) }
}

export const moreButton = (label, open) => h('button', { type: 'button', class: 'ib', 'aria-label': label, title: label,
  'aria-haspopup': 'menu', onClick: open }, icon('M3 8h.1M8 8h.1M13 8h.1', { size: 18, stroke: 2.5 }))

// Menu items every app window has.
export const appItems = (id, folder, say, openApp) => [
  { text: t('shopRun'), run: () => runOnDevice(id, say, openApp) },
  { text: t('menuShowFiles'), run: () => openApp('files', folder) },
]
