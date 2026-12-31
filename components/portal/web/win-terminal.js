// A session lasts until its window closes. The worker receives only one command
// at a time, so Ctrl+C can stop a read without losing history or the current path.
import { localNow, refresh } from './device.js'
import { h, icon, PATHS } from './dom.js'
import { language, t } from './i18n.js'
import { hint, shortcutLabel, terminalShortcut } from './shortcuts.js'

export function makeTerminal(body, { close, openApp, menu, frame }, first = '/') {
  const history = []
  let cwd = first, previous = '', status = 0, draft = '', recalled = 0
  let worker, busy = false, focused = false, timer
  const output = h('div', { class: 'term-output', role: 'log', 'aria-live': 'polite' })
  const input = h('input', { class: 'term-input', 'aria-label': t('termCommand'), spellcheck: 'false',
    autocomplete: 'off', autocapitalize: 'off', autocorrect: 'off', maxlength: 511, enterkeyhint: 'go' })
  const path = () => h('span', { class: 'directory', text: cwd === '/' ? '~' : '~' + cwd })
  const dollar = () => h('span', { class: 'prompt', text: ' $ ' })
  const prompt = h('span', { class: 'term-prompt', 'aria-hidden': 'true' }, path(), dollar())
  const reading = h('span', { class: 'hint', role: 'status' })
  const folderName = h('span', { text: cwd })
  const folder = h('button', { type: 'button', class: 'term-folder', title: t('menuShowFiles'),
    'aria-label': t('menuShowFiles'), onClick: () => openApp('files', cwd) },
  icon(PATHS.folder, { box: 256, fill: true, size: 18 }), folderName)
  const recent = h('button', { type: 'button', class: 'term-history', disabled: true, 'aria-haspopup': 'menu',
    onClick: e => menu(e, history.slice().reverse().map((command, i) => ({
      text: h('span', { class: 'term-entry', text: command, title: command }),
      run() { recall(i + 1 - recalled); input.focus() },
    }))) }, icon('M2 3v4h4M2 7a6 6 0 1 1 1 5M8 5v3l2 1'), t('termHistory'))
  const clear = hint(h('button', { type: 'button', class: 'ib', 'aria-label': t('keyClear'),
    onClick: () => { output.replaceChildren(); input.focus() } }, icon('M6 13H4L1 10l8-8 5 5-6 6zM5 6l5 5M8 13h6')), 'keyClear', 'terminal')
  const submit = h('button', { type: 'submit', class: 'ib', title: t('termRun'), 'aria-label': t('termRun') },
    icon('M13 3v7H2M6 6l-4 4 4 4'))
  const form = h('form', { class: 'term-line', onSubmit: e => { e.preventDefault(); input.focus(); run(false) } }, prompt, input, submit)
  body.classList.add('terminal')
  const bar = h('div', { class: 'term-bar' }, folder, h('span', { class: 'grow' }), recent, clear)
  body.append(bar, output, reading, form)
  frame({ bar })

  function scroll() { output.scrollTop = output.scrollHeight }
  function append(line) {
    output.append(line)
    if (output.childElementCount > 1000) output.firstElementChild.remove()
  }
  function print(text, colour = '') { append(h('div', { class: colour, text })) }
  function record(command) {
    const split = command.search(/[ |]/)
    append(h('div', {}, path(), dollar(), split < 0 ? command : command.slice(0, split),
      split < 0 ? null : h('span', { class: 'accent', text: command.slice(split) })))
    if (command && command !== history.at(-1)) {
      history.push(command)
      if (history.length > 12) history.shift()
    }
    input.value = ''
    recalled = 0
    scroll()
  }
  function ready() {
    clearTimeout(timer)
    reading.textContent = ''
    submit.disabled = input.readOnly = busy = false
    recent.disabled = !history.length
    folderName.textContent = cwd
    prompt.replaceChildren(path(), dollar())
    scroll()
  }
  function stop() {
    worker?.terminate()
    worker = null
    clearTimeout(timer)
  }
  function fail(reason) {
    stop()
    if (reason === 'auth') refresh()
    status = 1
    print(t(reason === 'length' ? 'termLimit' : 'termFailed'), 'error')
    ready()
  }
  function run(complete) {
    if (busy) return
    const command = input.value
    if (command.includes('\0')) return fail()
    if (new TextEncoder().encode(command).length > 511) return fail('length')
    if (!complete) record(command)
    if (!command && !complete) return
    recent.disabled = submit.disabled = busy = input.readOnly = true
    timer = setTimeout(() => {
      reading.textContent = t('termReading', { keys: shortcutLabel('keyBreak', 'terminal') || 'Esc' })
      scroll()
    }, 300)
    try {
      worker ??= new Worker('/terminal-worker.js')
      worker.onerror = () => fail()
      worker.onmessage = ({ data }) => {
        if (data.error) return fail(data.error)
        if (complete) input.value = data.input
        if (data.clear) output.replaceChildren()
        ;({ cwd, previous, status } = data)
        for (const [colour, text] of data.lines)
          print(text, ['', 'directory', 'prompt', 'error', 'muted', 'accent'][colour])
        ready()
      }
      worker.postMessage({ cwd, previous, status, history, command, complete, language: language(), now: localNow() })
    } catch { fail() }
  }
  function recall(delta) {
    const next = recalled + delta
    if (next < 0 || next > history.length) return
    if (!recalled) draft = input.value
    recalled = next
    input.value = next ? history.at(-next) : draft
    input.setSelectionRange(input.value.length, input.value.length)
  }
  input.addEventListener('keydown', e => {
    if (e.isComposing) return
    const action = terminalShortcut(e)
    const escape = e.key === 'Escape' && !e.metaKey && !e.ctrlKey && !e.altKey
    if (action === 'keyBreak' || (busy && escape)) {
      if (input.selectionStart !== input.selectionEnd) return
      if (busy) stop()
      else if (input.value) record(input.value)
      print('^C', 'muted')
      status = 130
      ready()
    } else if (busy) return
    else if (escape) close()
    else if (e.key === 'Tab' && !e.shiftKey && !e.ctrlKey && !e.metaKey && !e.altKey && input.selectionStart === input.value.length) run(true)
    else if (action === 'keyClear') output.replaceChildren()
    else if (action === 'keyLineStart') input.setSelectionRange(0, 0)
    else if (action === 'keyLineEnd') input.setSelectionRange(input.value.length, input.value.length)
    else if (action === 'keyCutStart') input.setRangeText('', 0, input.selectionStart, 'start')
    else if (action === 'keyCutEnd') input.setRangeText('', input.selectionEnd, input.value.length, 'end')
    else if (action === 'keyWord') {
      const prefix = input.value.slice(0, input.selectionStart)
      input.setRangeText('', prefix.replace(/\S+\s*$/, '').length, prefix.length, 'start')
    } else if (action === 'keyScrollUp' || action === 'keyScrollDown')
      output.scrollTop += (action === 'keyScrollUp' ? -1 : 1) * output.clientHeight * .8
    else if (action === 'keyHistoryPrev') recall(1)
    else if (action === 'keyHistoryNext') recall(-1)
    else return
    e.preventDefault()
  })
  output.addEventListener('click', () => { if (!window.getSelection()?.toString()) input.focus() })
  print(t('termTitle'), 'accent')
  print(t('termHint'), 'muted')
  return {
    active(on) {
      if (on && !focused) input.focus({ preventScroll: true })
      focused = on
    },
    open(folder) {
      if (busy) stop()
      if (folder !== cwd) { previous = cwd; cwd = folder }
      ready()
    },
    dispose: stop,
  }
}
