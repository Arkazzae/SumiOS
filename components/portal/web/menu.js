import { h } from './dom.js'
import { shortcutLabel } from './shortcuts.js'

// One menu per desktop. Only the element that supplies actions handles the right click.
export function makeMenu(desk) {
  let current = null, pressed = null
  const bar = new Map()
  desk.addEventListener('pointerdown', () => { pressed = null }, true)
  // Some browsers don't dispatch a contextmenu event for the keyboard shortcut.
  desk.addEventListener('keydown', e => {
    if (e.defaultPrevented || current || e.ctrlKey || e.metaKey || e.altKey ||
        !(e.key === 'ContextMenu' || (e.shiftKey && e.key === 'F10'))) return
    const request = new MouseEvent('contextmenu', { bubbles: true, cancelable: true })
    if (!e.target.dispatchEvent(request)) e.preventDefault()
  })

  function dismiss(restore = false) {
    if (!current) return
    const { box, origin, listeners, anchor } = current
    current = null
    listeners.abort()
    box.remove()
    anchor?.setAttribute('aria-expanded', 'false')
    if (restore && origin?.isConnected) origin.focus({ preventScroll: true })
  }

  // Open the first top-bar menu explicitly. Until dismissed, moving to another
  // title switches menus without another click. Ordinary context menus stay local.
  function bindMenu(button, items) {
    function show(e) {
      if (current?.anchor === button) return dismiss(true)
      menu(e, items(), button)
    }
    bar.set(button, show)
    button.setAttribute('aria-haspopup', 'menu')
    button.setAttribute('aria-expanded', 'false')
    // A mouse can press, scrub across titles, and release over a command.
    // Touch, keyboard and assistive activation use a regular click.
    button.addEventListener('pointerdown', e => {
      if (e.pointerType !== 'mouse' || e.button !== 0 || e.ctrlKey) return
      pressed = button
      show(e)
      e.preventDefault()
    })
    button.addEventListener('click', e => {
      if (!e.detail || pressed !== button) show(e)
      pressed = null
    })
    button.addEventListener('pointerenter', e => {
      if (e.pointerType === 'mouse' && current?.anchor && current.anchor !== button) show(e)
    })
    button.addEventListener('keydown', e => {
      if (e.key === 'ArrowDown' && !e.altKey && !e.ctrlKey && !e.metaKey) show(e)
    })
  }

  function menu(event, items, anchor = null) {
    if (event.defaultPrevented || event.target.closest('input, textarea, select, [contenteditable]')) return
    event.preventDefault()
    event.stopPropagation()
    dismiss()
    const origin = anchor || event.target.closest('button, a, [tabindex]') || document.activeElement
    const listeners = new AbortController()
    const box = h('div', { class: 'context-menu', role: 'menu', onContextmenu: e => e.preventDefault() })
    current = { box, origin, listeners, anchor }
    anchor?.setAttribute('aria-expanded', 'true')
    const buttons = []
    for (const item of items) {
      if (!item) {
        box.append(h('hr', { role: 'separator' }))
        continue
      }
      const keys = item.key && shortcutLabel(item.key, item.scope)
      const el = h(item.href ? 'a' : 'button', {
        type: item.href ? null : 'button', role: 'menuitem', tabindex: -1,
        href: item.href, download: item.download, class: item.danger ? 'danger' : '',
        onClick: () => { dismiss(true); item.run?.() },
      }, item.icon, item.text, keys ? h('span', { class: 'menu-keys', 'aria-hidden': 'true', text: keys }) : null)
      buttons.push(el)
      box.append(el)
    }
    desk.append(box)
    const dropdown = anchor || event.type === 'click'
    const target = (anchor || (dropdown ? event.currentTarget : event.target)).getBoundingClientRect()
    const keyboard = !event.button && !event.clientX && !event.clientY
    const width = box.offsetWidth, height = box.offsetHeight
    const x = anchor?.closest('.tb-left') ? target.left : dropdown ? target.right - width : keyboard ? target.left : event.clientX
    const y = dropdown ? target.bottom + 5 : keyboard ? target.bottom : event.clientY
    box.style.left = Math.max(6, Math.min(x, innerWidth - width - 6)) + 'px'
    box.style.top = Math.max(6, y + height + 6 <= innerHeight ? y : (dropdown ? target.top - 5 : y) - height) + 'px'

    box.addEventListener('keydown', e => {
      const i = buttons.indexOf(document.activeElement)
      if (anchor && (e.key === 'ArrowLeft' || e.key === 'ArrowRight')) {
        const titles = [...bar.keys()].filter(el => el.offsetWidth)
        const next = titles.indexOf(anchor) + (e.key === 'ArrowRight' ? 1 : -1)
        return bar.get(titles[(next + titles.length) % titles.length])(e)
      }
      if (e.key === 'Tab') return dismiss(true)
      if (e.key === ' ' && i >= 0) {
        e.preventDefault()
        return buttons[i].click()
      }
      if (e.key === 'Escape') {
        e.preventDefault()
        return dismiss(true)
      }
      const at = { ArrowDown: i + 1, ArrowUp: i - 1, Home: 0, End: buttons.length - 1 }[e.key]
      if (at === undefined) return
      e.preventDefault()
      buttons[(at + buttons.length) % buttons.length].focus()
    })
    const outside = e => { if (!box.contains(e.target) && !anchor?.contains(e.target)) dismiss() }
    const options = { capture: true, signal: listeners.signal }
    for (const type of ['pointerdown', 'focusin']) document.addEventListener(type, outside, options)
    document.addEventListener('scroll', e => {
      if (e.target.contains(origin)) dismiss()
    }, options)
    for (const type of ['blur', 'resize']) window.addEventListener(type, () => dismiss(), { signal: listeners.signal })
    box.addEventListener('pointermove', e => {
      const el = e.target.closest('[role=menuitem]')
      if (e.pointerType === 'mouse' && el && el !== document.activeElement) el.focus({ preventScroll: true })
    })
    if (anchor) box.addEventListener('pointerup', e => {
      if (!pressed || e.pointerType !== 'mouse' || e.button !== 0) return
      pressed = null
      e.target.closest('[role=menuitem]')?.click()
    })
    buttons[0].focus({ preventScroll: true })
  }
  return { menu, dismiss, bindMenu }
}
