// The News window in the Portal: the entries the device read from the feeds in the app's account.
'use strict'

const { t, h, el, label, rows } = ui
const TEXTS = {
  en: { title: 'RSS feeds', all: 'All sources' },
  pl: { title: 'Kanały RSS', all: 'Wszystkie źródła' },
  ru: { title: 'RSS-ленты', all: 'Все источники' },
  es: { title: 'Fuentes RSS', all: 'Todas las fuentes' },
  fr: { title: 'Flux RSS', all: 'Toutes les sources' },
  de: { title: 'RSS-Feeds', all: 'Alle Quellen' },
}

// A row is: source, title, time, text.
ui.start(TEXTS, async () => {
  const items = rows(await sumi.service('list'))
  const news = ui.reader({
    items,
    tabs: [[t('all'), ''], ...[...new Set(items.map(r => r[0]))].map(name => [name, name])],
    has: (r, source) => r[0] === source,
    entry: r => [el('svc-main', h('strong', { text: r[1] }), label(r[0])), label(r[2], 'svc-date')],
    open: async r => news.detail(r, [], h('h2', { text: r[1] }),
      el('svc-byline', label([r[0], r[2]].filter(Boolean).join(' · '))), h('div', { class: 'svc-copy', text: r[3] || t('noText') })),
  })
})
