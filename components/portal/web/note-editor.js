// The textarea is the source of truth in both modes. The preview only replaces the
// checkbox character, preserving whitespace, blank lines and unrelated text.
import { h, icon, PATHS } from './dom.js'
import { t } from './i18n.js'
import { BOX, listEdit, listKey, NOTE_LIMIT, taskCount } from './note-text.js'
import { hint } from './shortcuts.js'

const eye = 'M1 8Q8-2 15 8Q8 18 1 8ZM10.2 8a2.2 2.2 0 1 0-4.4 0 2.2 2.2 0 0 0 4.4 0'
const checklist = 'M1.5 4l1.3 1.4 2.5-3M7.5 4h7M1.5 9.5h3v3h-3zM7.5 11h7'
const bullets = 'M2.4 3.5h.2M2.4 8h.2M2.4 12.5h.2M6 3.5h8M6 8h8M6 12.5h8'

export function makeNoteEditor(onChange) {
  const title = h('input', { class: 'note-title', 'aria-label': t('noteTitle'), maxlength: 240 })
  const day = h('span', { class: 'note-day' })
  const area = h('textarea', { class: 'note-text', 'aria-label': t('noteText'), placeholder: t('noteWrite'), spellcheck: 'true' })
  const reader = h('div', { class: 'note-reader', tabindex: 0, hidden: true, 'aria-label': t('notePreview'), role: 'region' })
  const stats = h('span', { class: 'note-stats' })
  const limit = h('div', { class: 'note-limit', hidden: true, text: t('noteSize') })
  const meter = h('progress', { 'aria-label': t('noteChecklist') })
  const tally = h('span')
  const progress = h('span', { class: 'note-progress', hidden: true }, meter, tally)
  const sheet = h('div', { class: 'note-sheet' }, title, h('div', { class: 'note-meta' }, day, progress), limit, area, reader)
  const view = h('button', { type: 'button', class: 'note-view', onClick: toggleView })
  const tool = (id, d, run) => hint(h('button', { type: 'button', class: 'ib', 'aria-label': t(id), onClick: run },
    icon(d, { size: 19, stroke: 1.4 })), id, 'notes')
  const boxes = tool('noteChecklist', checklist, () => format('box'))
  const dots = tool('noteBullets', bullets, () => format('bullet'))

  function measure() {
    const value = area.value
    const { done, total } = taskCount(value)
    progress.hidden = !total
    if (total) {
      meter.max = total
      meter.value = done
      tally.textContent = t('noteProgress', { done, total })
    }
    const words = value.replace(/^- (?:\[[ xX]\] )?/gm, '').match(/\S+/g)?.length || 0
    stats.textContent = t('noteWords', { n: words }) + ' · ' + t('noteChars', { n: [...value].length })
    limit.hidden = new Blob([value]).size <= NOTE_LIMIT
    return total
  }

  function changed() {
    measure()
    onChange()
  }

  function renderPreview() {
    reader.replaceChildren()
    let offset = 0, tasks = 0
    for (const line of area.value.replace(/\n$/, '').split('\n')) {
      const match = BOX.exec(line)
      if (match) {
        const at = offset + 3
        const box = h('input', { type: 'checkbox', checked: match[1] !== ' ',
          'aria-label': match[2].trim() || t('noteTask', { n: tasks + 1 }), onChange: () => {
            const checked = match[1] === 'X' ? 'X' : 'x'
            area.setRangeText(box.checked ? checked : ' ', at, at + 1, 'preserve')
            changed()
          } })
        reader.append(h('label', { class: 'note-task' }, box, h('span', { text: match[2] })))
        tasks++
      } else {
        const bullet = line.startsWith('- ')
        reader.append(h('div', { class: bullet ? 'note-bullet' : '', text: bullet ? line.slice(2) : line }))
      }
      offset += line.length + 1
    }
    if (tasks) {
      reader.append(h('button', { type: 'button', class: 'note-add', onClick: () => {
        setPreview(false)
        const end = area.value.length
        replace({ from: end, to: end, text: area.value.endsWith('\n') ? '- [ ] ' : '\n- [ ] ' })
      } }, icon('M3 8h10M8 3v10'), t('noteAddTask')))
    }
  }

  function setPreview(on) {
    area.hidden = on
    reader.hidden = !on
    if (on) renderPreview()
    else reader.replaceChildren()
    const label = t(on ? 'noteEdit' : 'notePreview')
    view.replaceChildren(icon(on ? PATHS.rename : eye, { size: 17, stroke: 1.35 }), h('span', { text: label }))
    view.setAttribute('aria-label', label)
    hint(view, 'noteView', 'notes', label)
    boxes.hidden = dots.hidden = on
  }

  function toggleView() {
    const toPreview = !area.hidden
    const source = toPreview ? area : reader, target = toPreview ? reader : area
    const fraction = source.scrollTop / Math.max(1, source.scrollHeight - source.clientHeight)
    setPreview(toPreview)
    target.focus({ preventScroll: true })
    target.scrollTop = fraction * (target.scrollHeight - target.clientHeight)
  }

  // Keep the native undo history when the browser supports an undoable text insertion.
  function replace({ from, to, text, start = from + text.length, end = start }) {
    area.focus({ preventScroll: true })
    area.setSelectionRange(from, to)
    if (!document.execCommand?.('insertText', false, text)) {
      area.setRangeText(text, from, to)
      changed()
    }
    area.setSelectionRange(start, end)
  }

  function format(kind) {
    if (area.hidden) setPreview(false)
    replace(listEdit(area.value, area.selectionStart, area.selectionEnd, kind))
  }

  title.addEventListener('input', onChange)
  area.addEventListener('input', changed)
  sheet.addEventListener('keydown', e => {
    if (e.isComposing || e.ctrlKey || e.metaKey || e.altKey || e.shiftKey) return
    if (e.target === title && e.key === 'Enter') {
      e.preventDefault()
      if (area.hidden) setPreview(false)
      area.focus()
    }
    if (e.target !== area || area.selectionStart !== area.selectionEnd || !['Enter', 'Backspace'].includes(e.key)) return
    const edit = listKey(area.value, area.selectionStart, e.key)
    if (edit) { e.preventDefault(); replace(edit) }
  })

  function show(note) {
    title.value = note.title
    if (note.name) title.removeAttribute('placeholder')
    else title.placeholder = t('noteTitle')
    area.value = note.text
    area.setSelectionRange(0, 0)
    setPreview(measure() > 0)
    area.scrollTop = reader.scrollTop = 0
  }
  return {
    title, day, area, sheet, stats, show, tools: [boxes, dots, view],
    focus: () => (area.hidden ? reader : area).focus({ preventScroll: true }),
    commands: {
      noteView: toggleView, noteChecklist: () => format('box'), noteBullets: () => format('bullet'),
      noteTick: () => format('tick'),
    },
  }
}
