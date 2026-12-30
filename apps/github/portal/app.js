// The GitHub window in the Portal: the inbox, issues, pull requests and failed Actions of the
// repositories set in the app's account. Every call goes to the device's GitHub service through
// window.sumi, and nothing here reaches the network on its own.
'use strict'

const { t, h, el, label, button, icon, rows } = ui
const TEXTS = {
  en: { title: 'Repository', diff: 'View changes', details: 'Description' },
  pl: { title: 'Repozytorium', diff: 'Zmiany w kodzie', details: 'Opis' },
  ru: { title: 'Репозиторий', diff: 'Изменения в коде', details: 'Описание' },
  es: { title: 'Repositorio', diff: 'Ver cambios', details: 'Descripción' },
  fr: { title: 'Dépôt', diff: 'Voir les modifications', details: 'Description' },
  de: { title: 'Repository', diff: 'Änderungen anzeigen', details: 'Beschreibung' },
}
const PATHS = {
  p: 'M5 5a2 2 0 1 1-4 0 2 2 0 0 1 4 0M3 7v5M5 13a2 2 0 1 1-4 0 2 2 0 0 1 4 0M8 4h3q2 0 2 2v5M10 2L8 4l2 2M15 13a2 2 0 1 1-4 0 2 2 0 0 1 4 0',
  x: 'M14 8a6 6 0 1 1-12 0 6 6 0 0 1 12 0M6 6l4 4m0-4-4 4',
  i: 'M14 8a6 6 0 1 1-12 0 6 6 0 0 1 12 0M8 7.5v1',
}
const added = line => line.startsWith('+') ? 'ins' : line.startsWith('-') ? 'del' : line.startsWith('@@') ? 'hunk' : ''

// A row is: repository, kind (i, p or x), title, reference, number, author, time.
ui.start(TEXTS, async () => {
  if (!await ui.profile('hosts', 1)) return t('setup')
  const index = String(ui.index)
  const inbox = ui.reader({
    items: rows(await sumi.service('list', index)),
    tabs: [['Inbox', ''], ['Issues', 'i'], ['Pull requests', 'p'], ['Actions', 'x']],
    has: (r, kind) => r[1] === kind,
    entry: r => [el('gh-' + r[1], icon(PATHS[r[1]] || PATHS.i, { size: 18 })),
      el('svc-main', h('strong', { text: r[2] }), label(r[5] + ' · ' + r[6])), label(r[3], 'svc-ref')],
    open: r => read(r),
  })
  async function read(r, diff = false) {
    const reply = await sumi.service(diff ? 'diff' : 'read', [index, r[1], r[4]].join('\t'))
    const text = h('div', { class: 'svc-copy', text: reply || t('noText') })
    if (diff) {
      const [meta, ...lines] = reply.split('\n'), [file, plus, minus] = meta.split('\t')
      text.className = 'svc-diff'
      text.replaceChildren(el('diff-path', label(file), label(plus, 'added'), label(minus, 'deleted')),
        ...lines.map(line => h('div', { class: added(line), text: line || ' ' })))
    }
    inbox.detail(r, r[1] === 'p' ? [button(t(diff ? 'details' : 'diff'), () => ui.run(() => read(r, !diff)))] : [],
      h('h2', { text: r[2] }), el('svc-byline', label([r[3], r[5], r[6]].filter(Boolean).join(' · '))), text)
  }
})
