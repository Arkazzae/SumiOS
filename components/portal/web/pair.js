// The pairing screen: six digits from the device's screen, typed or pasted.
import { ApiError, post } from './api.js'
import { h } from './dom.js'
import { t } from './i18n.js'
import { showLook, wallpaper } from './look.js'

export function showPairing(root, paired, usb) {
  const digits = Array.from({ length: 6 }, (_, i) => h('input', {
    class: 'digit', inputmode: 'numeric', autocomplete: i ? 'off' : 'one-time-code',
    'aria-label': t('digit', { n: i + 1 }),
  }))
  const message = h('p', { class: 'pair-msg', role: 'status', 'aria-live': 'polite' })
  const go = h('button', { type: 'submit', class: 'go', text: t('connect') })
  let waitUntil = 0, tick = null

  // Fills the fields from `start` with the digits of `text`, as a paste of the whole code does.
  function fill(start, text) {
    const got = text.replace(/\D/g, '').slice(0, 6 - start)
    ;[...got].forEach((d, i) => { digits[start + i].value = d })
    digits[Math.min(start + got.length, 5)].focus()
    if (got.length && digits.every(d => d.value)) form.requestSubmit()
  }
  digits.forEach((input, i) => {
    input.addEventListener('input', () => {
      const v = input.value
      input.value = ''
      fill(i, v)
    })
    input.addEventListener('paste', e => {
      e.preventDefault()
      fill(i, e.clipboardData.getData('text'))
    })
    input.addEventListener('keydown', e => {
      if (e.key === 'Backspace' && !input.value && i) {
        digits[i - 1].value = ''
        digits[i - 1].focus()
        e.preventDefault()
      } else if (e.key === 'ArrowLeft' && i) digits[i - 1].focus()
      else if (e.key === 'ArrowRight' && i < 5) digits[i + 1].focus()
    })
  })

  function locked(seconds) {
    waitUntil = Date.now() + seconds * 1000
    clearInterval(tick)
    const show = () => {
      const left = Math.max(0, Math.ceil((waitUntil - Date.now()) / 1000))
      const time = `${Math.floor(left / 60)}:${String(left % 60).padStart(2, '0')}`
      message.textContent = t('codeWait', { time })
      const off = left > 0
      for (const d of digits) d.disabled = off
      go.disabled = off
      if (!off) {
        clearInterval(tick)
        message.textContent = ''
        digits[0].focus()
      }
    }
    show()
    tick = setInterval(show, 1000)
  }

  const form = h('form', { class: 'pair-form', onSubmit: async e => {
    e.preventDefault()
    if (go.disabled) return
    const code = digits.map(d => d.value).join('')
    if (code.length < 6) {
      message.textContent = t('codeShort')
      return digits.find(d => !d.value).focus()
    }
    go.disabled = true
    try {
      await post('/api/pair', { code })
      clearInterval(tick)
      paired()
    } catch (err) {
      go.disabled = false
      if (err instanceof ApiError && err.word === 'wait') return locked(err.body.wait)
      message.textContent = t({ code: 'codeWrong', locked: 'codeLocked' }[err.word] ?? 'offline')
      for (const d of digits) d.value = ''
      digits[0].focus()
    }
  } },
    h('fieldset', {},
      h('legend', { text: t('codeLegend') }),
      h('div', { class: 'digits' }, digits.slice(0, 3), h('span', { class: 'gap', 'aria-hidden': 'true' }), digits.slice(3))),
    h('div', { class: 'pair-go' }, go, message))

  root.replaceChildren(h('div', { class: 'pair' }, wallpaper,
    h('header', { class: 'pair-head' },
      h('img', { src: '/wordmark.svg', alt: 'SumiOS', width: 96, height: 21 }),
      h('span', { class: 'quiet', text: location.host })),
    h('main', { class: 'pair-main' },
      h('section', { class: 'pair-intro' },
        h('h1', {}, t('connectTitle'), h('br'), h('span', { class: 'thin', text: t('connectTitle2') })),
        h('p', { class: 'lead', text: t('connectLead') })),
      form),
    h('div', { class: 'pair-notes' },
      h('section', { class: 'panel' }, h('h2', { text: t('addressTitle') }), h('p', { text: t('addressText') })),
      h('section', { class: 'panel' }, h('h2', { text: t(usb ? 'homeTitle' : 'airTitle') }),
        h('p', { text: t(usb ? 'homeText' : 'airText') })))))
  document.title = `SumiOS · ${t('pairing')}`
  showLook()
  digits[0].focus()
}
