import { h } from './dom.js'
import { t } from './i18n.js'
import { assignShortcut, bindingKey, captureShortcut, conflict, customized, keyCaps, keyLabel,
  sections, shortcutRows } from './shortcuts.js'

export function makeShortcutSettings(panel) {
  const search = h('input', { type: 'search', class: 'field', 'aria-label': t('keySearch'),
    placeholder: t('keySearch'), onInput: () => draw() })
  const scope = h('select', { class: 'field', 'aria-label': t('keySection'), onChange: () => draw() },
    h('option', { value: '', text: t('keyAll') }), sections.map(value => h('option', { value, text: t(value) })))
  const list = h('div', { class: 'key-rows' })
  const status = h('span', { class: 'quiet small grow', role: 'status', text: t('keyLocal') })
  const reset = h('button', { type: 'button', class: 'btn', text: t('keyResetAll'), onClick: () => {
    if (window.confirm(t('keyResetConfirm'))) {
      update()
      search.focus()
    }
  } })
  panel.append(h('div', { class: 'key-filters' }, search, scope), list,
    h('div', { class: 'key-footer' }, status, reset))

  function update(slot, chord) {
    const saved = assignShortcut(slot, chord)
    status.textContent = t(saved ? 'keyLocal' : 'keySession')
    status.dataset.error = !saved
    draw(slot)
  }

  function draw(focus) {
    const top = list.scrollTop
    let origin
    list.replaceChildren()
    reset.disabled = !customized()
    for (const section of sections) {
      if (scope.value && section !== scope.value) continue
      const group = h('div', { class: 'pref-group' })
      for (const { id, slots } of shortcutRows(section, search.value, true)) {
        const choices = h('div', { class: 'key-choices' })
        for (const slot of slots) {
          const chord = bindingKey(slot)
          const label = keyLabel(chord) || t('keyUnbound')
          const button = h('button', { type: 'button', class: 'key-choice', 'aria-haspopup': 'dialog',
            'aria-label': t('keyEdit', { name: t(id), keys: label }), title: t('keyCustomize'),
            'data-binding': slot.name, 'data-changed': String(chord !== slot.initial),
            onClick: () => edit(slot) }, label)
          if (slot === focus) origin = button
          choices.append(button)
        }
        group.append(h('div', { class: 'pref-row' }, h('span', { text: t(id) }), choices))
      }
      if (group.childElementCount) list.append(h('h3', { text: t(section) }), group)
    }
    if (!list.childElementCount) list.append(h('p', { class: 'quiet', text: t('keyNone') }))
    list.scrollTop = focus ? top : 0
    if (focus) (origin || search).focus({ preventScroll: true })
  }

  function edit(slot) {
    const original = bindingKey(slot)
    let candidate = original
    const preview = h('div', { class: 'key-preview', tabindex: -1, 'aria-live': 'polite' })
    const message = h('p', { class: 'small', id: 'key-instructions', role: 'status' })
    const save = h('button', { type: 'button', class: 'btn primary', text: t('save'), onClick: () => {
      dialog.close()
      update(slot, candidate)
    } })
    const dialog = h('dialog', { class: 'key-recorder', 'aria-labelledby': 'key-action',
      'aria-describedby': 'key-instructions', onClose: () => dialog.remove() },
      h('div', { class: 'quiet small', text: t(slot.section) }),
      h('h2', { id: 'key-action', text: t(slot.id) }), preview, message,
      h('div', { class: 'key-options' },
        h('button', { type: 'button', text: t('keyDefault', { keys: keyLabel(slot.initial) }),
          onClick: () => propose(slot.initial) }),
        h('button', { type: 'button', text: t('keyDisable'), onClick: () => propose('') })),
      h('div', { class: 'key-footer' },
        h('button', { type: 'button', class: 'btn', text: t('cancel'), onClick: () => dialog.close() }), save))
    function propose(key) {
      const used = conflict(slot, key)
      candidate = key
      preview.replaceChildren(...(key ? keyCaps(key) : [t(key === null ? 'keyInvalid' : 'keyUnbound')]))
      message.dataset.error = String(key === null || !!used)
      message.textContent = used ? t('keyTaken', { name: t(used.id), section: t(used.section) })
        : t(key === null ? 'keyTryAgain' : 'keyPress')
      save.disabled = key === null || !!used || key === original
    }

    // Keep recorded keys inside the modal, including shortcuts already in use.
    dialog.addEventListener('keydown', e => {
      e.stopPropagation()
      const plain = !e.altKey && !e.metaKey && !e.ctrlKey
      if (e.key === 'Escape' || (plain && e.key === 'Tab')) return
      if (plain && e.target.tagName === 'BUTTON' && ['Enter', ' '].includes(e.key)) return
      e.preventDefault()
      if (e.repeat || e.isComposing || ['Alt', 'AltGraph', 'Meta', 'Control', 'Shift'].includes(e.key)) return
      if (plain && e.key === 'Enter' && !e.shiftKey) return save.click()
      preview.focus()
      propose(captureShortcut(slot, e))
    })
    dialog.addEventListener('click', e => { if (e.target === dialog) dialog.close() })
    panel.append(dialog)
    propose(original)
    dialog.showModal()
    preview.focus()
  }
  draw()
  return {
    filter(section, query) {
      scope.value = query ? '' : section
      search.value = query
      draw()
      search.focus()
    },
  }
}
