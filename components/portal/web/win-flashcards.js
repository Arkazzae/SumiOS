// Flashcards: the decks of /flashcards. A deck is a sheet of questions and answers to type or paste.
import { bytes, cleanName, fileUrl, freeName, put, q, request } from './api.js'
import { files, makeAsk, makeFolder, moreButton, showFiles } from './app-parts.js'
import { CARDS_MAX, checkDeck, FILES_MAX, isEmpty, isHalf, newCard, oneLine, parseDeck, parseRows, SIZE_MAX, writeDeck } from './cards-tsv.js'
import { cardChanged, localNow, onCardChange } from './device.js'
import { download, h, icon, PATHS } from './dom.js'
import { errorText, locale, t, when } from './i18n.js'
import { hint } from './shortcuts.js'

const FOLDER = '/flashcards'
const READ_MAX = 8 * SIZE_MAX // A longer file is no deck, and not worth the wait.
const path = name => FOLDER + '/' + name
const blank = () => ({ name: null, title: '', time: 0, bom: '', cards: [], tail: '', eol: '\n' })
const kb = size => new Intl.NumberFormat(locale(), { maximumFractionDigits: 1 }).format(size / 1024)

export function makeFlashcards(body, { menu, openApp, frame }, first) {
  let decks = [], deck = blank(), saved = '', busy = false, disposed = false, scan = 0
  let compact = body.clientWidth < 650, browsing = false, collapsed = false

  // --- The parts, in the layout of Notes ---

  const status = h('span', { class: 'note-status', role: 'status' })
  const banner = h('div', { class: 'note-banner', role: 'alert', hidden: true })
  const { bar: question, ask, close: closeQuestion } = makeAsk()
  const title = h('input', { class: 'note-title', 'aria-label': t('cardsName'), placeholder: t('cardsUntitled'), spellcheck: 'false',
    autocomplete: 'off', onInput: () => changed(), onKeydown: e => {
      if (e.key !== 'Enter' || e.isComposing || e.ctrlKey || e.metaKey) return
      e.preventDefault()
      focusCard(0)
    } })
  const count = h('span'), room = h('span'), meter = h('progress', { max: 1, 'aria-label': t('cardsRoom') })
  const rows = h('div', { class: 'card-rows' })
  const tip = h('p', { class: 'card-tip', text: t('cardsPaste') })
  const table = h('div', { class: 'card-table' }, h('div', { class: 'card-heads', 'aria-hidden': 'true' },
    h('span', { text: t('cardsQuestion') }), h('span', { text: t('cardsAnswer') })), rows, tip)
  const locked = h('p', { class: 'empty', hidden: true })
  const results = h('div', { class: 'note-results' })
  const side = h('div', { class: 'note-side', onKeydown: e => {
    const all = [...results.querySelectorAll('.note-item')], at = all.indexOf(e.target)
    const to = { ArrowDown: at + 1, ArrowUp: at - 1, Home: 0, End: all.length - 1 }[e.key]
    if (at < 0 || to === undefined || e.ctrlKey || e.metaKey || e.altKey) return
    e.preventDefault()
    all[to]?.focus()
  } }, results)
  const sideButton = h('button', { type: 'button', class: 'ib', 'aria-label': t('cardsSide'), title: t('cardsSide'), onClick: toggleSide },
    icon('M1.5 2.5h13v11h-13zM6 3v10', { size: 19, stroke: 1.35 }))
  const add = hint(h('button', { type: 'button', class: 'note-new', 'aria-label': t('cardsNew'), onClick: fresh },
    icon('M3 8h10M8 3v10'), h('span', { text: t('cardsNew') })), 'cardsNew', 'flashcards')
  const more = moreButton(t('cardsMore'), e => menu(e, [
    ...deck.locked ? [] : [
      { text: t('saveCopy'), key: 'saveCopy', scope: 'flashcards', run: () => save(true) },
      { text: t('menuDownload'), run: () => download(new Blob([writeDeck(deck)], { type: 'text/tab-separated-values' }),
        (cleanName(title.value) || t('cardsUntitled')) + '.tsv') },
    ],
    ...deck.name ? [{ text: t('menuDelete'), run: () => remove(deck.name) }] : [], null,
    showFiles(FOLDER, openApp),
    { text: t('prefsReload'), key: 'prefsReload', scope: 'flashcards', run: reload },
  ]))
  const saveButton = hint(h('button', { type: 'button', class: 'btn white', text: t('save'), onClick: () => save() }), 'save', 'flashcards')
  const actions = h('div', { class: 'note-actions' }, h('span', { class: 'grow' }), more, saveButton)
  const main = h('div', { class: 'note-main' }, banner, h('div', { class: 'note-sheet' }, title,
    h('div', { class: 'note-meta' }, count, h('span', { class: 'note-progress' }, meter, room)), table, locked),
  question, h('div', { class: 'note-foot' }, status))
  body.classList.add('notes-pane', 'cards-pane')
  const nav = h('div', { class: 'note-nav' }, sideButton, add), bar = h('div', { class: 'note-bar' }, nav, actions)
  body.append(bar, h('div', { class: 'note-layout' }, side, main))
  frame({ bar, side: nav })

  function layout() {
    side.hidden = compact ? !browsing : collapsed
    actions.hidden = main.hidden = compact && browsing
    sideButton.setAttribute('aria-expanded', String(!side.hidden))
  }
  function toggleSide() {
    if (compact) browsing = !browsing
    else collapsed = !collapsed
    layout()
  }
  const resize = new ResizeObserver(([entry]) => {
    if (!entry.contentRect.width || compact === entry.contentRect.width < 650) return
    compact = !compact
    browsing = false
    layout()
  })
  resize.observe(body)

  // `undo` takes back a paste or a deleted card until the next change.
  function say(message, error = false, undo) {
    status.replaceChildren(message, undo ? h('button', { type: 'button', class: 'card-undo', text: t('undo'), onClick: undo }) : '')
    status.classList.toggle('pending', error)
  }
  const dirty = () => title.value !== deck.title || (!deck.locked && writeDeck(deck) !== saved)
  const discard = () => !busy && (!dirty() || window.confirm(t('keyDiscard')))

  // --- The sheet ---

  // Why the app would not open this deck, or nothing.
  function trouble({ count, size, half } = checkDeck(deck)) {
    if (half >= 0) return t(deck.cards[half].q ? 'cardsNoAnswer' : 'cardsNoQuestion', { n: half + 1 })
    if (count > CARDS_MAX) return t('cardsTooMany', { n: count - CARDS_MAX, max: CARDS_MAX })
    if (size > SIZE_MAX) return t('cardsTooLong', { size: kb(size - SIZE_MAX) })
    return ''
  }
  function changed(message = '', undo) {
    const state = checkDeck(deck), wrong = deck.locked ? '' : trouble(state)
    count.textContent = t('cardsOf', { n: state.count, max: CARDS_MAX })
    room.textContent = t('cardsSize', { size: kb(state.size), max: SIZE_MAX / 1024 })
    meter.value = Math.max(state.count / CARDS_MAX, state.size / SIZE_MAX)
    meter.parentElement.classList.toggle('over', state.count > CARDS_MAX || state.size > SIZE_MAX)
    tip.hidden = state.count > 0
    if (undo) say(message, false, undo)
    else if (wrong) say(wrong, true)
    else say(message || (dirty() ? t('unsaved') : ''))
  }

  // Texts of a card grow to show all of it. Enter goes to the next question, like in a spreadsheet.
  function draw(card) {
    const field = side => h('textarea', { rows: 1, spellcheck: 'false', autocomplete: 'off', 'data-side': side, onInput: e => {
      const el = e.target, value = side === 'a' && !/[\r\n]/.test(el.value) ? el.value : oneLine(el.value)
      if (value !== el.value) {
        const at = el.selectionStart
        el.value = value
        el.setSelectionRange(at, at)
      }
      card[side] = value
      card.tab = false
      mark(card)
      grow()
      changed()
    } })
    const no = h('span', { class: 'card-no', 'aria-hidden': 'true' }), texts = [field('q'), field('a')]
    const cross = h('button', { type: 'button', class: 'ib', tabindex: -1, title: t('cardsDelete'), onClick: () => drop(card) },
      icon(PATHS.close, { box: 14 }))
    texts[0].value = card.q
    texts[1].value = card.a
    card.no = no
    card.texts = texts
    card.cross = cross
    card.el = h('div', { class: 'card-row' }, no, ...texts, cross)
    mark(card)
  }
  function mark(card) {
    const half = isHalf(card)
    card.el.classList.toggle('half', half)
    for (const text of card.texts) text.placeholder = half && !text.value ? t('cardsMissing') : ''
    card.cross.hidden = isEmpty(card)
  }
  // There is always one empty card at the end to type into.
  function grow() {
    const last = deck.cards.at(-1)
    if (last && isEmpty(last)) return
    deck.cards.push(newCard())
    sheet()
  }
  function sheet() {
    deck.cards.forEach((card, i) => {
      if (!card.el) draw(card)
      card.no.textContent = i + 1
      card.texts[0].setAttribute('aria-label', t('cardsQuestion') + ' ' + (i + 1))
      card.texts[1].setAttribute('aria-label', t('cardsAnswer') + ' ' + (i + 1))
      card.cross.setAttribute('aria-label', t('cardsDelete') + ' ' + (i + 1))
      // Moving a row that is already in its place would take the focus from it.
      if (rows.children[i] !== card.el) rows.insertBefore(card.el, rows.children[i] ?? null)
    })
    while (rows.children.length > deck.cards.length) rows.lastElementChild.remove()
  }
  const at = el => deck.cards.findIndex(card => card.el.contains(el))
  function focusCard(i, side = 0) {
    const el = deck.cards[i]?.texts[side]
    if (!el) return
    el.focus()
    el.select()
    el.closest('.card-row').scrollIntoView({ block: 'nearest' })
  }
  function replace(cards, message) {
    const was = deck.cards
    deck.cards = cards
    sheet()
    grow()
    changed(message, () => {
      deck.cards = was
      sheet()
      grow()
      changed()
      focusCard(0)
    })
  }
  function drop(card) {
    const i = deck.cards.indexOf(card), next = deck.cards[i + 1]
    if (i < 0 || busy) return
    // The empty lines above it stay in the file.
    const rest = deck.cards.filter(c => c !== card)
    if (next && card.before) rest[i] = { ...next, before: card.before + next.before, el: null }
    replace(rest, t('cardsDeleted', { n: i + 1 }))
    focusCard(Math.min(i, deck.cards.length - 1))
  }
  rows.addEventListener('keydown', e => {
    if (e.isComposing || e.ctrlKey || e.metaKey || e.altKey || e.target.tagName !== 'TEXTAREA') return
    const el = e.target, i = at(el), side = el.dataset.side === 'q' ? 0 : 1, one = el.scrollHeight < 48
    if (e.key === 'Enter') focusCard(i + (e.shiftKey ? -1 : 1))
    else if (e.shiftKey) return
    else if (e.key === 'ArrowUp' && i && (one || !el.selectionEnd)) focusCard(i - 1, side)
    else if (e.key === 'ArrowDown' && (one || el.selectionStart === el.value.length)) focusCard(i + 1, side)
    else if (e.key === 'Backspace' && i && isEmpty(deck.cards[i])) {
      if (i < deck.cards.length - 1) drop(deck.cards[i])
      focusCard(i - 1, 1)
    } else return
    e.preventDefault()
  })
  // Rows from a spreadsheet become cards after this one. Answers alone fill the empty answers.
  rows.addEventListener('paste', e => {
    const text = e.clipboardData?.getData('text/plain') ?? ''
    if (e.target.tagName !== 'TEXTAREA' || !/[\t\r\n]/.test(text.trim())) return
    e.preventDefault()
    if (busy) return
    const lines = parseRows(text), i = at(e.target), all = [...deck.cards]
    let added = lines.map(line => newCard(line[0], line.slice(1).filter(Boolean).join(' '))), from = i + 1
    if (e.target.dataset.side === 'a' && lines.every(line => line.length === 1)) {
      for (from = i; added.length && all[from]?.q && !all[from].a; from++) all[from] = { ...all[from], a: added.shift().q, el: null }
      added = added.map(card => newCard('', card.q))
    } else if (isEmpty(all[i])) all.splice(from = i, 1)
    all.splice(from, 0, ...added)
    replace(all, t('cardsPasted', { n: lines.length }))
    focusCard(Math.min(from + added.length, deck.cards.length - 1))
  })

  // --- The decks ---

  const titleOf = name => name.slice(0, -4)
  async function entries() {
    const found = await files(FOLDER)
    return found.entries.filter(e => /.\.tsv$/i.test(e.name)).sort((a, b) => b.time - a.time)
  }
  function line(entry) {
    const { state } = entry
    entry.line.textContent = !state ? '' : state.ok ? t('cardsCount', { n: state.count }) : t('cardsBad')
  }
  function listDecks() {
    const now = localNow()
    results.replaceChildren(h('div', { class: 'note-list' }, decks.map(entry => {
      const current = entry.name === deck.name
      entry.line = h('span', { class: 'ni-line' })
      line(entry)
      return h('button', { type: 'button', class: 'note-item' + (current ? ' on' : ''), title: titleOf(entry.name), 'aria-current': current ? 'true' : null,
        onClick: () => open(path(entry.name)), onContextmenu: e => menu(e, [
          { text: t('menuOpen'), run: () => open(path(entry.name)) },
          { text: t('menuRename'), run: async () => { if (await open(path(entry.name))) { title.focus(); title.select() } } },
          { text: t('menuDownload'), href: fileUrl(path(entry.name), true), download: entry.name },
          { text: t('menuDelete'), run: () => remove(entry.name) },
        ]) }, h('span', { class: 'ni-title', text: titleOf(entry.name) }), entry.line, h('span', { class: 'ni-day', text: when(entry.time, now) }))
    })), decks.length ? '' : h('p', { class: 'ni-empty', text: t('cardsNone') }),
    decks.length > FILES_MAX ? h('p', { class: 'ni-empty', text: t('cardsManyFiles', { n: FILES_MAX }) }) : '')
  }
  // How many cards each deck has, one file at a time.
  async function countAll() {
    const mine = ++scan
    for (const entry of decks.slice(0, 2 * FILES_MAX)) {
      if (entry.state) continue
      let state = { ok: false }
      if (entry.size <= SIZE_MAX) try {
        const found = parseDeck(await bytes(path(entry.name)))
        if (found) state = checkDeck(found)
      } catch { continue }
      if (mine !== scan || disposed) return
      entry.state = state
      line(entry)
    }
  }
  function relist(found) {
    const old = new Map(decks.map(entry => [entry.name + entry.time + ' ' + entry.size, entry.state]))
    decks = found.map(entry => ({ ...entry, state: old.get(entry.name + entry.time + ' ' + entry.size) }))
    listDecks()
    countAll()
  }

  function show(next) {
    deck = next
    title.value = deck.title
    title.disabled = !!deck.locked
    saved = deck.locked ? '' : writeDeck(deck)
    banner.hidden = true
    table.hidden = !!deck.locked
    locked.hidden = !deck.locked
    main.querySelector('.note-meta').hidden = !!deck.locked
    if (deck.locked) locked.textContent = t('cardsUnreadable')
    sheet()
    if (!deck.locked) grow()
    table.scrollTop = 0
    changed()
    browsing = false
    layout()
    listDecks()
  }
  function work(on) {
    busy = on
    table.inert = on
    add.disabled = more.disabled = on
    saveButton.disabled = on || !!deck.locked
  }
  function fresh() {
    if (!discard()) return
    show(blank())
    work(false)
    title.focus()
  }
  // Opens a deck, or the newest one. A deck is read again only when asked to.
  async function open(p, again = false) {
    const name = p?.split('/').pop()
    if (busy) return false
    if (name && name === deck.name && !again) { browsing = false; layout(); return true }
    if (!discard()) return false
    work(true)
    say(t('loading'))
    try {
      const found = await entries()
      const entry = name ? found.find(e => e.name === name) : found[0]
      let next = blank()
      if (entry) {
        const read = entry.size > READ_MAX ? null : parseDeck(await bytes(path(entry.name)))
        next = { ...read ?? { cards: [], locked: true }, name: entry.name, title: titleOf(entry.name), time: entry.time }
      }
      if (disposed) return false
      relist(found)
      show(next)
      if (name && !entry) say(t('e_missing'), true)
      return true
    } catch (e) {
      if (disposed) return false
      if (!rows.children.length) show(deck)
      say(errorText(e), true)
      return false
    } finally { work(false) }
  }
  const reload = () => open(deck.name && path(deck.name), true)

  async function remove(name) {
    if (busy || !await ask(t('calDeleteOne', { name: titleOf(name) }), t('yesDelete'))) return
    work(true)
    try {
      await request('DELETE', '/api/file?path=' + q(path(name)))
      if (deck.name === name) { deck = blank(); title.value = ''; saved = '' }
      cardChanged(FOLDER)
    } catch (e) { return say(errorText(e), true) } finally { work(false) }
    if (deck.name) relist(await entries().catch(() => decks.filter(entry => entry.name !== name)))
    else open()
  }

  function conflict(time) {
    const copy = hint(h('button', { type: 'button', class: 'btn white', text: t('saveCopy'), onClick: () => save(true) }), 'saveCopy', 'flashcards')
    banner.replaceChildren(h('span', { text: t('cardsConflict', { time: when(time, localNow()) }) }), copy,
      h('button', { type: 'button', class: 'btn', text: t('reload'), onClick: reload }))
    banner.hidden = false
    say('')
    copy.focus()
  }
  async function save(copy = false) {
    if (busy || deck.locked) return
    const head = title.value, value = writeDeck(deck), state = checkDeck(deck), write = copy || !deck.name || value !== saved
    if (write && !state.ok) {
      say(trouble(state) || t('cardsNothing'), true)
      if (state.half >= 0) focusCard(state.half, deck.cards[state.half].q ? 1 : 0)
      else if (!state.count) focusCard(0)
      return
    }
    const wanted = cleanName(head) || t('cardsUntitled')
    let { name, time } = copy ? { name: null, time: 0 } : deck
    const had = name
    work(true)
    say(t('saving'))
    try {
      const found = await entries()
      const others = found.map(e => e.name).filter(n => n !== name)
      const free = base => freeName(others, n => base + (n === 1 ? '' : ' ' + n) + '.tsv')
      if (!name) {
        await makeFolder(FOLDER)
        name = free(copy ? wanted + ' (' + t('copySuffix') + ')' : wanted)
      } else if (wanted !== deck.title) {
        const current = found.find(e => e.name === name)
        if (current && current.time > time) return conflict(current.time)
        const to = free(wanted)
        const entry = await (await request('POST', '/api/move?from=' + q(path(name)) + '&to=' + q(path(to)))).json()
        // The new name holds even if the next request fails.
        Object.assign(deck, { name: name = to, title: titleOf(to), time: time = entry.time })
      }
      if (write) time = (await put(path(name), new Blob([value]), time)).time
      Object.assign(deck, { name, time, title: titleOf(name) })
      saved = value
      if (title.value === head) title.value = deck.title
      banner.hidden = true
      if (disposed) return
      relist(await entries().catch(() => decks))
      // The app keeps the score of a deck by its content.
      changed(t(had && write ? 'cardsSaved' : 'saved'))
      cardChanged(FOLDER)
    } catch (e) {
      if (e.word === 'changed' && name === had && had) conflict(e.body.time)
      else say(e.word === 'changed' ? t('e_exists') : errorText(e), true)
    } finally { work(false) }
  }

  const off = onCardChange(folder => { if (!busy && !dirty() && (!folder || folder === FOLDER)) reload() })
  layout()
  open(first)
  return {
    open: p => { if (p) open(p) }, dirty,
    commands: { cardsNew: fresh, save, saveCopy: () => save(true), prefsReload: reload, cardsDelete: () => {
      const card = deck.cards[at(document.activeElement)]
      if (card && !isEmpty(card)) drop(card)
    } },
    dispose() { disposed = true; closeQuestion(); resize.disconnect(); off() },
  }
}
