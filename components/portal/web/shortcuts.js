// The dispatcher, menu labels, tooltips, preferences and help share these bindings.
import { h, icon, PATHS } from './dom.js'
import { fold, t } from './i18n.js'

const mac = () => /Mac|iPhone|iPad/.test(navigator.platform)
const listKeys = { keyUp: 'ArrowUp', keyDown: 'ArrowDown' }
const defaults = {
  desk: {
    search: 'Alt+Space Mod+K', shortcuts: 'Mod+/ ?', widgets: 'Alt+G', full: 'Alt+Shift+F',
    keyDesktop: 'Alt+0', keyCycle: 'Alt+`', keyReverse: 'Alt+Shift+`',
    minimize: 'Alt+M', keyMax: 'Alt+Enter', close: 'Alt+W', prefsReload: 'Alt+R',
    keyLeftHalf: 'Ctrl+Alt+ArrowLeft', keyRightHalf: 'Ctrl+Alt+ArrowRight', tiles: 'Alt+Y',
    goLeft: 'Alt+Shift+ArrowLeft', goRight: 'Alt+Shift+ArrowRight', goUp: 'Alt+Shift+ArrowUp', goDown: 'Alt+Shift+ArrowDown',
    swapLeft: 'Ctrl+Alt+Shift+ArrowLeft', swapRight: 'Ctrl+Alt+Shift+ArrowRight',
    swapUp: 'Ctrl+Alt+Shift+ArrowUp', swapDown: 'Ctrl+Alt+Shift+ArrowDown',
    overview: 'Alt+O', roomPrev: 'Alt+[', roomNext: 'Alt+]', moveRoomPrev: 'Alt+Shift+[', moveRoomNext: 'Alt+Shift+]',
  },
  dock: {
    launcher: 'Alt+1', screen: 'Alt+2', files: 'Alt+3', notes: 'Alt+4', paint: 'Alt+5',
    store: 'Alt+6', settings: 'Alt+7 Mod+,', terminal: 'Alt+8 Ctrl+`', dev: 'Alt+Shift+D',
  },
  files: {
    keyFind: 'Mod+F', newFolder: 'Mod+Enter', upload: 'Alt+U', keyParent: 'Alt+ArrowUp Backspace',
    fileBack: 'Alt+ArrowLeft', fileForward: 'Alt+ArrowRight', fileList: 'Mod+Shift+L', fileGrid: 'Mod+Shift+G',
    ...listKeys, keyFirst: 'Home', keyLast: 'End',
    menuRename: 'F2', menuDelete: 'Delete', menuTerminal: 'Alt+T', prefsReload: 'Alt+R',
  },
  notes: {
    noteSearch: 'Mod+F', newNote: 'Mod+Enter', save: 'Mod+S', saveCopy: 'Mod+Shift+S',
    noteChecklist: 'Mod+Shift+9', noteBullets: 'Mod+Shift+8', noteTick: 'Mod+Shift+Enter',
    noteView: 'Mod+Shift+E', prefsReload: 'Alt+R', ...listKeys,
  },
  paint: {
    newDrawing: 'Mod+Enter', saveDevice: 'Mod+S', saveCopy: 'Mod+Shift+S', undo: 'Mod+Z',
    redo: 'Mod+Shift+Z Ctrl+Y', pencil: 'P', brush: 'B', spray: 'A', fill: 'G', eraser: 'E', pick: 'I',
    paintLine: 'L', paintRect: 'R', paintEllipse: 'O', paintHand: 'H', paintSolid: 'F', paintSwap: 'X',
    keySmaller: '[', keyLarger: ']', paintGrid: 'D', paintOut: '-', paintIn: '= Shift+=', paintFit: '0',
  },
  calendar: { calNew: 'Mod+Enter', save: 'Mod+S', calToday: 'Alt+T', calPrev: 'PageUp', calNext: 'PageDown', prefsReload: 'Alt+R' },
  flashcards: { cardsNew: 'Mod+Enter', save: 'Mod+S', saveCopy: 'Mod+Shift+S', cardsDelete: 'Mod+Shift+Backspace', prefsReload: 'Alt+R' },
  reader: { bookSearch: 'Mod+F', bookAdd: 'Alt+U', prefsReload: 'Alt+R' },
  radio: {
    radioAdd: 'Mod+Enter', save: 'Mod+S', undo: 'Mod+Z', radioUp: 'Alt+ArrowUp', radioDown: 'Alt+ArrowDown',
    ...listKeys, menuDelete: 'Delete', prefsReload: 'Alt+R',
  },
  music: { musicNew: 'Mod+Enter', upload: 'Alt+U', ...listKeys, menuDelete: 'Delete', prefsReload: 'Alt+R' },
  recorder: { ...listKeys, menuDelete: 'Delete', prefsReload: 'Alt+R' },
  sushi: { sushiSend: 'Mod+Enter' },
  store: { shopSearch: 'Mod+F', shopRefresh: 'Alt+R', ...listKeys },
  settings: { save: 'Mod+S', prefsSearch: 'Mod+F' },
  terminal: {
    keyHistoryPrev: 'ArrowUp Ctrl+P', keyHistoryNext: 'ArrowDown Ctrl+N',
    keyBreak: 'Ctrl+C', keyClear: 'Ctrl+L', keyLineStart: 'Ctrl+A', keyLineEnd: 'Ctrl+E',
    keyCutStart: 'Ctrl+U', keyCutEnd: 'Ctrl+K', keyWord: 'Ctrl+W',
    keyScrollUp: 'Shift+ArrowUp', keyScrollDown: 'Shift+ArrowDown',
  },
  screen: { kbdOff: 'Alt+K', shot: 'Alt+S', screenPause: 'Alt+P', screenPad: 'Alt+J' },
}

// Native focus, activation and the escape route from device control stay available.
const guide = {
  desk: { keyMenu: 'Shift+F10', keyExit: 'Escape' },
  dock: { keyMove: 'ArrowLeft ArrowRight', keyReorder: 'Shift+ArrowLeft Shift+ArrowRight', keyOpen: 'Enter' },
  files: { keyFile: 'Enter', keyMenu: 'Shift+F10' },
  notes: { menuOpen: 'Enter' },
  screen: { keyRelease: 'Esc×2' },
  store: { menuOpen: 'Enter', keyBack: 'Escape' },
  settings: { keyTabs: 'ArrowLeft ArrowRight ArrowUp ArrowDown', keyEnds: 'Home End' },
  terminal: { keyComplete: 'Tab', close: 'Escape' },
}
export const sections = Object.keys(defaults)
const groups = {}
for (const [section, actions] of Object.entries(defaults)) {
  groups[section] = {}
  for (const [id, keys] of Object.entries(actions)) {
    groups[section][id] = keys.split(' ').map((initial, i) => ({
      section, id, initial, name: section + '.' + id + (i ? '.' + i : ''),
    }))
  }
}

const storage = 'sumios.shortcuts.v1'
let overrides = {}
export const bindingKey = slot => overrides[slot.name] ?? slot.initial
export const customized = () => Object.keys(overrides).length > 0
const allSlots = Object.values(groups).flatMap(group => Object.values(group).flat())
const aliases = chord => chord.startsWith('Mod+') ? ['Ctrl', 'Meta'].map(m => chord.replace('Mod', m)) : [chord]
const globalKey = slot => slot.section === 'dock' || (slot.section === 'desk' && slot.id !== 'prefsReload')

export function conflict(slot, chord) {
  if (!chord) return
  const keys = aliases(chord)
  return allSlots.find(other => {
    if (slot === other || (other.section !== slot.section && !globalKey(slot) && !globalKey(other))) return false
    const used = bindingKey(other)
    // Terminal's Ctrl+K has always taken precedence over the desktop's in its input.
    if (chord === slot.initial && used === other.initial &&
        [slot.name, other.name].every(name => name === 'desk.search.1' || name === 'terminal.keyCutEnd')) return false
    return aliases(used).some(key => keys.includes(key))
  })
}

const navigation = ['ArrowUp', 'ArrowDown', 'ArrowLeft', 'ArrowRight', 'PageUp', 'PageDown', 'Home', 'End', 'Insert']
const functionKey = key => /^F(?:[1-9]|1\d|2[0-4])$/.test(key)
function valid(slot, chord) {
  if (chord === '') return true
  if (typeof chord !== 'string' || chord === 'Shift+F10') return false
  const parsed = /^(?:Ctrl\+|Meta\+)?(?:Alt\+)?(?:Shift\+)?([^+]+)$/.exec(chord)
  if (!parsed) return false
  const key = parsed[1]
  if (navigation.includes(key) || functionKey(key)) return true
  // The Terminal always has a prompt. Plain text, deletion and activation belong to it.
  const modified = /^(Ctrl|Meta|Alt)\+/.test(chord)
  if (slot.section === 'terminal' && !modified) return false
  if (key === 'Enter' || key === 'Space') return modified
  return key === 'Backspace' || key === 'Delete' || (/^[!-~]$/.test(key) && key === key.toUpperCase())
}

// Read the full set before checking for collisions so swaps survive reload.
if (typeof window !== 'undefined') {
  try {
    const saved = JSON.parse(localStorage.getItem(storage) || '{}')
    for (const slot of allSlots) {
      const chord = saved?.[slot.name] ?? (slot.name === 'desk.search.1' ? saved?.['desk.launcher'] : undefined)
      if (valid(slot, chord) && chord !== slot.initial) overrides[slot.name] = chord
    }
    // A new default in a later release must not erase a user's existing shortcuts.
    for (const slot of allSlots) {
      if (Object.hasOwn(overrides, slot.name)) continue
      if (conflict(slot, slot.initial)) overrides[slot.name] = ''
    }
    for (const slot of allSlots) {
      if (conflict(slot, bindingKey(slot))) overrides[slot.name] = ''
    }
  } catch { /* Storage may be disabled. */ }
}

export function assignShortcut(slot, chord) {
  if (!slot) overrides = {}
  else if (chord === slot.initial) delete overrides[slot.name]
  else overrides[slot.name] = chord
  for (const el of document.querySelectorAll('[data-shortcut]')) hint(el, ...hints.get(el))
  try {
    if (customized()) localStorage.setItem(storage, JSON.stringify(overrides))
    else localStorage.removeItem(storage)
    return true
  } catch { return false }
}

const symbols = { ArrowUp: '↑', ArrowDown: '↓', ArrowLeft: '←', ArrowRight: '→', Escape: 'Esc',
  'Esc×2': 'Esc × 2', Backspace: '⌫', PageDown: 'PgDn', PageUp: 'PgUp' }
function display(key) {
  if (key === 'Mod') return mac() ? '⌘' : 'Ctrl'
  if (key === 'Meta' && mac()) return '⌘'
  if (key === 'Space') return t('keySpace')
  if (key === 'Alt' && mac()) return '⌥'
  return symbols[key] || key
}
export function keyLabel(chord) {
  return chord.split('+').map(display).join(' + ')
}
export const keyCaps = chord => chord.split('+').map(key => h('kbd', { text: display(key) }))
function combos(id, scope) {
  const slots = groups[scope]?.[id] || groups.desk[id] || groups.dock[id] || []
  return slots.map(bindingKey).filter(Boolean)
}
export function shortcutLabel(id, scope) {
  return keyLabel(combos(id, scope)[0] || '')
}
export function moveInList(items, key) {
  if (!items.length) return
  const i = items.indexOf(document.activeElement)
  const index = key === 'Home' ? 0 : key === 'End' ? items.length - 1
    : key === 'ArrowDown' ? Math.min(items.length - 1, i + 1) : i < 0 ? items.length - 1 : Math.max(0, i - 1)
  items[index].focus()
}

const hints = new WeakMap()
export function hint(el, id, scope, label = t(id)) {
  hints.set(el, [id, scope, label])
  el.dataset.shortcut = id
  const keys = combos(id, scope)
  const text = keys.length ? label + '  ·  ' + keyLabel(keys[0]) : label
  if (el.classList.contains('dt')) el.dataset.tip = text
  else el.title = text
  if (keys.length) el.setAttribute('aria-keyshortcuts', keys.map(key =>
    key.replace('Mod', mac() ? 'Meta' : 'Control').replace('Ctrl', 'Control')).join(' '))
  else el.removeAttribute('aria-keyshortcuts')
  return el
}

// Normalize the recorder and the dispatcher identically, including Option on a Mac.
const punctuation = { Backquote: '`', Minus: '-', Equal: '=', BracketLeft: '[', BracketRight: ']',
  Semicolon: ';', Quote: "'", Comma: ',', Period: '.', Slash: '/', Backslash: '\\' }
// On a Mac Option types letters. Option+Space is only another space, so a shortcut may have it.
const typingAccent = e => e.altKey && e.code !== 'Space' && (e.key === 'Dead' || (e.key.length === 1 && /[^\x20-\x7e]/.test(e.key)))
function chordOf(e) {
  if (e.isComposing || e.getModifierState('AltGraph') || (e.ctrlKey && e.metaKey)) return ''
  let key = e.key.length === 1 ? e.key.toUpperCase() : e.key
  if (e.code === 'Space') key = 'Space'
  if ((e.altKey && /^Key[A-Z]$/.test(e.code)) || ((e.shiftKey || e.altKey) && /^Digit\d$/.test(e.code))) key = e.code.slice(-1)
  if (key !== '?' && (e.altKey || e.ctrlKey || e.metaKey || e.shiftKey) && punctuation[e.code]) key = punctuation[e.code]
  return (e.ctrlKey ? 'Ctrl+' : e.metaKey ? 'Meta+' : '') + (e.altKey ? 'Alt+' : '') +
    (e.shiftKey && key !== '?' ? 'Shift+' : '') + key
}
export function captureShortcut(slot, e) {
  const key = chordOf(e)
  if (!key || !valid(slot, key) || (slot.section === 'terminal' && typingAccent(e))) return null
  return aliases(slot.initial).includes(key) ? slot.initial : key
}
function match(scope, key) {
  for (const [id, slots] of Object.entries(groups[scope] || {})) {
    if (slots.some(slot => aliases(bindingKey(slot)).includes(key))) return id
  }
}
export function terminalShortcut(e) {
  if (typingAccent(e)) return
  const key = chordOf(e)
  if (key) return match('terminal', key)
}

// Only consume a chord if the foreground app or the desktop implements it.
export function handleShortcut(e, scope, commands, desktop) {
  if (e.defaultPrevented || e.target.closest?.('[role=menu], [role=alertdialog], .inline, dialog[open]')) return
  const key = chordOf(e)
  if (!key) return
  const editing = e.target.closest?.('input, textarea, select, [contenteditable]')
  const mod = e.metaKey || e.ctrlKey
  if (editing && !mod && !e.altKey && !functionKey(e.key)) return
  if (editing && mod && !e.altKey && ['a', 'c', 'v', 'x', 'z', 'y'].includes(e.key.toLowerCase())) return
  if (editing && typingAccent(e)) return
  if (editing && mac() && e.altKey && !e.ctrlKey && e.key.startsWith('Arrow')) return // It selects words there.
  if (scope === 'terminal' && match('terminal', key)) return
  for (const [section, actions] of [[scope, commands], ['desk', desktop], ['dock', desktop]]) {
    if (!actions) continue
    const id = match(section, key)
    if (!id || !Object.hasOwn(actions, id)) continue
    e.preventDefault()
    if (!e.repeat || ['keyUp', 'keyDown', 'keySmaller', 'keyLarger'].includes(id)) actions[id]()
    return
  }
}

const WIDE = /^(keyMax|key(Left|Right)Half|tiles|overview|(go|swap)[A-Z].*|(moveR|r)oom.*)$/ // A phone shows one window.
const normalize = s => fold(s).replace(/\s*\+\s*/g, '+')
export function* shortcutRows(section, search, editing = false) {
  const query = normalize(search.trim())
  const group = groups[section]
  for (const id of Object.keys(editing ? group : { ...group, ...guide[section] })) {
    if (id === 'full' && !document.fullscreenEnabled) continue
    if (section === 'desk' && WIDE.test(id) && matchMedia('(max-width: 760px)').matches) continue
    const keys = group[id] ? combos(id, section) : guide[section][id].split(' ')
    if (!editing && !keys.length) continue
    const searchable = editing ? [...keys, ...group[id].map(slot => slot.initial)] : keys
    const terms = [t(section), t(id), ...searchable.flatMap(key => [key.replace('Mod', 'Ctrl'), key.replace(/Mod|Meta/, 'Cmd'),
      key.replace('Alt', 'Option'), keyLabel(key)])]
    if (query && !normalize(terms.join(' ')).includes(query)) continue
    yield { id, keys, slots: group[id] }
  }
}

export function makeShortcuts(desk, customize) {
  const list = h('div', { class: 'key-list' })
  const nav = h('nav', { 'aria-label': t('shortcuts') })
  const picker = h('select', { class: 'field key-sections', 'aria-label': t('shortcuts'),
    onChange: () => select(picker.value) })
  const search = h('input', { type: 'search', class: 'field', placeholder: t('keySearch'),
    'aria-label': t('keySearch'), onInput: draw })
  let origin
  function close() {
    dialog.close()
    if (origin?.isConnected) origin.focus({ preventScroll: true })
  }
  const dialog = h('dialog', { class: 'key-guide', 'aria-labelledby': 'key-title' },
    h('header', {}, h('h2', { id: 'key-title', text: t('shortcuts') }), search,
      h('button', { type: 'button', class: 'ib', 'aria-label': t('keyCustomize'), title: t('keyCustomize'),
        onClick: () => { close(); customize(current, search.value) } }, icon(PATHS.rename)),
      h('button', { type: 'button', class: 'ib', 'aria-label': t('close'), onClick: close },
        icon(PATHS.close, { box: 14 }))),
    h('div', { class: 'key-content' }, nav, picker, list))
  desk.append(dialog)
  let current = 'desk'
  function select(section) {
    current = section
    search.value = ''
    draw()
  }
  const tabs = new Map()
  for (const section of sections) {
    const button = h('button', { type: 'button', text: t(section), onClick: () => select(section) })
    tabs.set(section, button)
    nav.append(button)
    picker.append(h('option', { value: section, text: t(section) }))
  }
  function draw() {
    const query = search.value.trim()
    picker.hidden = !!query
    picker.value = current
    list.replaceChildren()
    for (const [section, tab] of tabs) {
      tab.setAttribute('aria-pressed', String(!query && section === current))
      if (!query && section !== current) continue
      const rows = h('dl')
      for (const { id, keys } of shortcutRows(section, query)) {
        rows.append(h('div', {}, h('dt', { text: t(id) }), h('dd', {},
          keys.map((key, i) => h('span', {}, i ? h('small', { text: t('keyOr') }) : null, keyCaps(key))))))
      }
      if (rows.childElementCount) list.append(h('h3', { text: t(section) }), rows)
    }
    if (!list.childElementCount) list.append(h('p', { class: 'quiet', text: t('keyNone') }))
    list.scrollTop = 0
  }
  dialog.addEventListener('click', e => { if (e.target === dialog) close() })
  dialog.addEventListener('keydown', e => {
    if (e.isComposing || !(e.key === 'Escape' || ((e.ctrlKey || e.metaKey || e.altKey) && match('desk', chordOf(e)) === 'shortcuts'))) return
    e.preventDefault()
    e.stopPropagation()
    close()
  })
  return {
    get open() { return dialog.open },
    show(section, fallback) {
      origin = desk.contains(document.activeElement) ? document.activeElement : fallback
      current = tabs.has(section) ? section : 'desk'
      search.value = ''
      draw()
      dialog.showModal()
      search.focus()
      tabs.get(current).scrollIntoView({ block: 'nearest', inline: 'nearest' })
    },
  }
}
