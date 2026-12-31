// Reader: the shelf of /books. Titles, covers and progress come from what the app keeps on the card.
// A small EPUB the app has not opened yet is looked into here.
import { bytes, cleanName, fileUrl, list, put, request } from './api.js'
import { files, makeAsk, makeFolder, moreButton, showFiles } from './app-parts.js'
import { bookFolder, bookId, COVER_H, COVER_W, coverColour, coverPixels, isBook, isEpub, parseInfo, parseShelf, readEpub,
  SHELF_MAX, TEXT_MAX, titleOf } from './book-files.js'
import { cardChanged, localNow, onCardChange } from './device.js'
import { h, icon } from './dom.js'
import { errorText, fold, locale, size, t, when } from './i18n.js'
import { hint } from './shortcuts.js'

const FOLDER = '/books'
const SMALL = 2 << 20 // A larger book is not worth sending over for its cover.
const path = name => FOLDER + '/' + name
const none = e => { if (e.word !== 'missing') throw e; return null }

export function makeReader(body, { menu, openApp, frame }, first) {
  let books = [], kept = new Set(), chosen = null, room = null, busy = false, disposed = false, looking = false, telling = false
  const waiting = new Set(), urls = new Set(), stop = new AbortController()

  // --- The parts ---

  const status = h('p', { class: 'msg', role: 'status' })
  const say = (message, error = false) => {
    status.textContent = message
    status.classList.toggle('error', error)
  }
  const count = h('span', { class: 'book-count' })
  const search = hint(h('input', { type: 'search', class: 'field', placeholder: t('bookSearch'), 'aria-label': t('bookSearch'),
    onInput: () => { choose(null); draw() } }), 'bookSearch', 'reader')
  const picker = h('input', { type: 'file', multiple: true, accept: '.epub,.txt', hidden: true, onChange: () => {
    upload([...picker.files])
    picker.value = ''
  } })
  const add = hint(h('button', { type: 'button', class: 'btn white', 'aria-label': t('bookAdd'), onClick: () => picker.click() },
    icon('M3 8h10M8 3v10'), h('span', { text: t('bookAdd') })), 'bookAdd', 'reader')
  const more = moreButton(t('bookMore'), e => menu(e, [showFiles(FOLDER, openApp), null,
    { text: t('prefsReload'), key: 'prefsReload', scope: 'reader', run: load }]))
  const shelf = h('div', { class: 'book-shelf' })
  const panel = h('aside', { class: 'book-panel', hidden: true })
  const progress = h('progress', { max: 1, hidden: true, 'aria-label': t('bookAdd') })
  const { bar: question, ask, close: closeQuestion } = makeAsk()
  body.classList.add('reader-pane')
  const top = h('div', { class: 'book-bar' }, search, count, h('span', { class: 'grow' }), more, add, picker)
  body.append(top, h('div', { class: 'book-main' }, shelf, panel), question, progress, status)
  frame({ bar: top })

  // --- A book ---

  // The app draws the title on a flat colour when there is no picture.
  function cover(book) {
    if (book.url) return h('img', { class: 'book-cover', src: book.url, alt: '' })
    if (book.pixels) {
      const el = h('canvas', { class: 'book-cover', width: COVER_W, height: COVER_H })
      el.getContext('2d').putImageData(new ImageData(book.pixels, COVER_W, COVER_H), 0, 0)
      return el
    }
    return h('span', { class: 'book-cover made', 'aria-hidden': 'true', style: { background: coverColour(book.title) } }, h('b', { text: book.title }), h('small', { text: book.author }))
  }
  const read = book => book.read === null ? t('bookNew') : book.read === 1000 ? t('bookDone') : t('bookRead', { p: Math.floor(book.read / 10) })
  const bar = book => h('span', { class: 'book-read', 'aria-hidden': 'true' }, h('i', { style: { width: book.read / 10 + '%' } }))
  function fill(book) {
    book.el.replaceChildren(cover(book), book.read === null ? '' : bar(book), h('strong', { text: book.title }), book.author ? h('small', { text: book.author }) : '')
    book.el.setAttribute('aria-label', [book.title, book.author, read(book)].filter(Boolean).join(', '))
  }
  function set(book, about) {
    if (about.title) book.title = about.title
    if (about.author) book.author = about.author
    book.trouble ||= about.trouble
    if (about.cover) urls.add(book.url = URL.createObjectURL(about.cover))
  }
  const whole = async book => new Blob([await (await request('GET', fileUrl(path(book.name)), { signal: stop.signal })).arrayBuffer()])

  // What the app already knows about a book, then what is inside a small one.
  async function look(book) {
    const folder = bookFolder(book.id)
    let cover = 'unknown'
    if (kept.has(folder.split('/').pop())) {
      const info = parseInfo(await bytes(folder + '/info').catch(none) ?? new Uint8Array(), book.size)
      if (info) {
        ({ cover } = info)
        set(book, { ...info, cover: null })
        if (cover === 'made') book.pixels = coverPixels(await bytes(folder + '/cover').catch(none) ?? new Uint8Array())
        if (cover === 'made' && !book.pixels) cover = 'unknown'
      }
    }
    if (cover === 'unknown' && isEpub(book.name) && book.size <= SMALL && !book.trouble) await inside(book)
  }
  async function inside(book) {
    if (book.opened) return
    book.opened = true
    try { set(book, await readEpub(await whole(book))) } catch (e) { book.opened = false; throw e }
  }
  // Only the books on the screen, one at a time.
  async function next() {
    if (looking || busy) return
    looking = true
    while (waiting.size && !busy && !disposed) {
      const [book] = waiting
      waiting.delete(book)
      if (book.known || !books.includes(book)) continue
      book.known = true
      try { await look(book) } catch { if (disposed) break; book.known = false; continue }
      if (disposed) break
      fill(book)
      if (chosen === book) detail()
    }
    looking = false
  }
  const seen = new IntersectionObserver(entries => {
    for (const { isIntersecting, target } of entries) {
      const book = books.find(b => b.el === target)
      if (!book || book.known) continue
      if (isIntersecting) waiting.add(book)
      else waiting.delete(book)
    }
    next()
  }, { root: shelf, rootMargin: '120px' })

  // --- The shelf ---

  function draw() {
    const term = fold(search.value.trim())
    const shown = term ? books.filter(b => fold(b.title + ' ' + b.author + ' ' + b.name).includes(term)) : books
    const part = (title, some) => some.length ? [title ? h('h2', { text: title }) : '', h('ul', {}, some.map(book => h('li', {}, book.el)))] : []
    const lately = term ? [] : shown.filter(b => b.recent), rest = shown.filter(b => !lately.includes(b))
    shelf.replaceChildren(...part(t('bookLately'), lately), ...part(lately.length ? t('bookRest') : '', rest),
      ...(books.length > SHELF_MAX ? [h('p', { class: 'book-note', text: t('bookMany', { n: SHELF_MAX }) })] : []),
      ...(shown.length ? [] : [term ? h('p', { class: 'empty', text: t('bookNoMatch') })
        : h('div', { class: 'book-none' }, h('strong', { text: t('bookNone') }), h('p', { text: t('bookHint') }))]))
    count.textContent = books.length ? t('bookCount', { n: books.length }) : ''
    search.hidden = !books.length
    const first = shown.find(b => b === chosen) ?? shown[0]
    for (const book of books) book.el.tabIndex = book === first ? 0 : -1
  }
  function make(entry, record) {
    const book = { ...entry, id: bookId(entry.name), title: titleOf(entry.name), author: '', recent: 0, read: null, trouble: '', ...record }
    if (!book.recent) book.read = null
    book.el = h('button', { type: 'button', class: 'book', 'aria-pressed': 'false', onClick: () => choose(book), onContextmenu: e => menu(e, [
      { text: t('menuDownload'), href: fileUrl(path(book.name), true), download: book.name },
      { text: t('menuDelete'), run: () => remove(book) }]) })
    fill(book)
    seen.observe(book.el)
    return book
  }
  const byTitle = new Intl.Collator(locale(), { numeric: true, sensitivity: 'base' })
  async function load(pick) {
    if (busy) return
    busy = true
    const wanted = typeof pick === 'string' ? pick : chosen?.name
    if (!books.length) shelf.replaceChildren(h('p', { class: 'empty', text: t('loading') }))
    try {
      const found = await files(FOLDER)
      const own = found.missing ? [] : (await list('/books/.reader').catch(none))?.entries ?? []
      const index = own.some(e => e.name === 'shelf') ? parseShelf(await bytes('/books/.reader/shelf').catch(none) ?? new Uint8Array()) : new Map()
      if (disposed) return
      kept = new Set(own.map(e => e.name))
      room = found.total ? found.free : null
      const old = new Map(books.map(b => [b.name + '/' + b.time + '/' + b.size, b]))
      seen.disconnect()
      books = found.entries.filter(e => isBook(e.name)).map(entry => {
        const before = old.get(entry.name + '/' + entry.time + '/' + entry.size), record = index.get(bookId(entry.name))
        if (!before) return make(entry, record)
        Object.assign(before, { recent: record?.recent ?? 0, read: record?.recent ? record.read : null })
        fill(before)
        seen.observe(before.el)
        return before
      }).sort((a, b) => b.recent - a.recent || byTitle.compare(a.title, b.title))
      say('')
      draw()
      choose(books.find(b => b.name === wanted) ?? null, false)
    } catch (e) {
      if (disposed) return
      if (!books.length) shelf.replaceChildren(h('p', { class: 'empty' }, errorText(e), ' ', h('button', { type: 'button', class: 'btn', text: t('prefsReload'), onClick: load })))
      else say(errorText(e), true)
    } finally {
      busy = false
      next()
    }
  }
  shelf.addEventListener('keydown', e => {
    const all = [...shelf.querySelectorAll('.book')], at = all.indexOf(e.target)
    if (at < 0 || e.ctrlKey || e.metaKey || e.altKey || e.shiftKey) return
    // Up and down go to the nearest cover of the row above or below, also across the headings.
    const box = e.target.getBoundingClientRect(), middle = el => el.getBoundingClientRect().left
    const row = down => {
      const past = all.filter(el => down ? el.getBoundingClientRect().top > box.top + 1 : el.getBoundingClientRect().top < box.top - 1)
      const top = (down ? past[0] : past.at(-1))?.getBoundingClientRect().top
      return past.filter(el => Math.abs(el.getBoundingClientRect().top - top) < 2)
        .sort((a, b) => Math.abs(middle(a) - box.left) - Math.abs(middle(b) - box.left))[0]
    }
    const to = { ArrowRight: () => all[at + 1], ArrowLeft: () => all[at - 1], ArrowDown: () => row(true), ArrowUp: () => row(false),
      Home: () => all[0], End: () => all.at(-1), Delete: () => { remove(books.find(b => b.el === e.target)) } }[e.key]
    if (!to) return
    e.preventDefault()
    const el = to()
    if (!el) return
    e.target.tabIndex = -1
    el.tabIndex = 0
    el.focus()
  })

  // --- One book ---

  function detail() {
    const book = chosen
    panel.hidden = !book
    body.classList.toggle('picked', !!book)
    if (!book) return panel.replaceChildren()
    const focus = panel.contains(document.activeElement) && document.activeElement.className
    const fact = (name, value) => [h('dt', { text: name }), h('dd', { text: value })]
    panel.replaceChildren(h('button', { type: 'button', class: 'ib book-close', 'aria-label': t('close'), title: t('close'), onClick: back }, icon('M2.5 2.5l9 9M11.5 2.5l-9 9', { box: 14 })), cover(book), h('h3', { text: book.title }), book.author ? h('p', { class: 'book-author', text: book.author }) : '',
    book.trouble ? h('p', { class: 'book-trouble', text: t(book.trouble === 'locked' ? 'bookLocked' : 'bookBroken') })
      : h('p', { class: 'book-state' }, read(book), book.read === null ? '' : bar(book)),
    h('dl', {}, fact(t('bookFile'), book.name), fact(t('bookSize'), size(book.size)), fact(t('bookChanged'), when(book.time, localNow()))),
    h('div', { class: 'book-actions' }, h('a', { class: 'btn', href: fileUrl(path(book.name), true), download: book.name, text: t('menuDownload') }),
      h('button', { type: 'button', class: 'btn danger', text: t('menuDelete'), onClick: () => remove(book) })))
    // On a phone the shelf with the button that had the focus is out of the way.
    if (focus) panel.querySelector('.' + focus.split(' ').at(-1))?.focus()
    else if (document.activeElement === book.el && !shelf.offsetWidth) panel.querySelector('.book-close').focus()
  }
  function back() {
    const { el } = chosen
    choose(null)
    el.focus()
  }
  panel.addEventListener('keydown', e => {
    if (e.key !== 'Escape') return
    e.preventDefault()
    back()
  })
  function choose(book, scroll = true) {
    chosen = book
    for (const b of books) b.el.setAttribute('aria-pressed', String(b === book))
    detail()
    if (!book) return
    if (scroll) book.el.scrollIntoView({ block: 'nearest' })
    // The app's cover is small, so the one being looked at is taken from the book.
    if (book.pixels && !book.url && book.size <= SMALL) inside(book).then(() => {
      if (disposed) return
      fill(book)
      if (chosen === book) detail()
    }, () => {})
  }

  // Other windows hear of a change here. This one reads the folder itself.
  function tell() {
    telling = true
    cardChanged(FOLDER)
    telling = false
  }
  async function remove(book) {
    if (busy || !await ask(t('calDeleteOne', { name: book.title }), t('yesDelete')) || busy) return
    busy = true
    let error
    try { await request('DELETE', fileUrl(path(book.name))) } catch (e) { error = e }
    busy = false
    if (disposed) return
    if (!error) {
      if (chosen === book) chosen = null
      tell()
    }
    await load()
    if (error) say(errorText(error), true)
  }

  // Why the app would not open a file that is about to be sent, or nothing.
  async function trouble(file) {
    if (!isEpub(file.name)) return file.size > TEXT_MAX ? 'bookBroken' : ''
    return { locked: 'bookLocked', broken: 'bookBroken' }[(await readEpub(file)).trouble] ?? ''
  }
  async function upload(chosenFiles) {
    if (busy || !chosenFiles.length) return
    busy = true
    add.disabled = true
    let sent = 0, last = '', error = ''
    try {
      await makeFolder(FOLDER)
      for (const file of chosenFiles) {
        const [, base, end] = /^(.*?)(\.[^.]*)?$/s.exec(file.name), name = cleanName(base) + (end ?? '')
        if (disposed) return
        if (!isBook(name)) { error = file.name + ' · ' + t('bookFormats'); continue }
        const why = await trouble(file)
        if (why && !await ask(file.name + ': ' + t(why) + ' ' + t('bookAnyway'), t('bookSend'))) continue
        const current = books.find(b => b.name.toLowerCase() === name.toLowerCase())
        if (current && !await ask(t('confirmReplace', { name: current.name }), t('yesReplace'))) continue
        // Known before a whole book has gone over the cable for nothing.
        if (room !== null && file.size > room) { error = file.name + ' · ' + t('e_full'); continue }
        const update = p => {
          progress.value = p
          say(t('sending', { name: file.name, p: Math.round(p * 100) }))
        }
        progress.hidden = false
        update(0)
        try {
          const entry = await put(path(current?.name ?? name), file, current?.time ?? 0, { progress: update })
          if (room !== null) room -= entry.size
          last = entry.name
          sent++
        } catch (e) { error = file.name + ' · ' + (e.word === 'changed' ? t('fileChanged') : errorText(e)) }
      }
    } catch (e) { error = errorText(e) } finally {
      busy = false
      add.disabled = false
      progress.hidden = true
    }
    if (disposed) return
    if (sent) {
      search.value = ''
      tell()
      await load(last)
      chosen?.el.scrollIntoView({ block: 'nearest' })
    }
    say(error || (sent ? t('fileSent', { n: sent }) : ''), !!error)
  }
  body.addEventListener('dragover', e => {
    if (![...e.dataTransfer.types].includes('Files')) return
    e.preventDefault()
    if (!busy) body.classList.add('drop')
  })
  body.addEventListener('dragleave', e => { if (!body.contains(e.relatedTarget)) body.classList.remove('drop') })
  body.addEventListener('drop', e => {
    e.preventDefault()
    body.classList.remove('drop')
    upload([...e.dataTransfer.files])
  })

  const off = onCardChange(folder => { if (!telling && (!folder || folder === FOLDER)) load() })
  const pick = to => String(to).split('/').at(-1)
  load(first && pick(first))
  return {
    open: to => load(pick(to)).then(() => chosen?.el.scrollIntoView({ block: 'nearest' })),
    commands: { bookSearch: () => { search.focus(); search.select() }, bookAdd: () => picker.click(), prefsReload: () => load() },
    dispose() {
      disposed = true
      stop.abort()
      closeQuestion()
      seen.disconnect()
      off()
      for (const url of urls) URL.revokeObjectURL(url)
    },
  }
}
