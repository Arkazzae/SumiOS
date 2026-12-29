// The bridge between an app's Portal window and the Portal, as window.sumi.
// The window runs in a sandbox with no address of its own. It reaches the device only
// through these calls, and the Portal checks each one against the app's portal.json.
//
//   const hello = await sumi.ready()        // { id, version, language }
//   const text = await sumi.service('list', '0')
//                                           // a call declared "binary" gives a Uint8Array
//   sumi.account()                          // the Portal's own form for the app's account
//   if (await sumi.confirm('Stop “web”?')) …  // a question drawn in this window
//   sumi.unsaved(true)                      // the Portal asks before it closes the window
//   await sumi.receive({ profile: 0, folder: 'docs', name: 'a.txt', size: 28 })
//   await sumi.send({ profile: 0, folder: 'docs' })
//                                           // 'done' or 'cancelled', only for FTP's window: the
//                                           // Portal asks, then moves files from or to /ftp
//
// A refused or failed call rejects with an Error whose `word` says why: denied, too-large,
// busy, closed, blocked or failed. A device error also has the device's `code`.
(() => {
  'use strict'
  const waiting = new Map()
  const CANCEL = { en: 'Cancel', pl: 'Anuluj', ru: 'Отмена', es: 'Cancelar', fr: 'Annuler', de: 'Abbrechen' }
  let next = 1, words = { ok: 'OK', cancel: CANCEL.en }

  addEventListener('message', e => {
    const m = e.data
    if (e.source !== parent || !m || m.sumi !== 1 || !waiting.has(m.reply)) return
    const { resolve, reject } = waiting.get(m.reply)
    waiting.delete(m.reply)
    if (!m.error) return resolve(m.value)
    const error = new Error(m.error)
    error.word = m.error
    if (Number.isInteger(m.code)) error.code = m.code
    reject(error)
  })

  function ask(op, fields) {
    return new Promise((resolve, reject) => {
      const call = next++
      waiting.set(call, { resolve, reject })
      // The Portal's address is not known here, and the answer comes only from the parent.
      parent.postMessage({ sumi: 1, call, op, ...fields }, '*')
    })
  }

  // The Portal runs one service call at a time, so the next one waits here for the last.
  let last = Promise.resolve()
  function queued(op, fields) {
    const answer = last.then(() => ask(op, fields))
    last = answer.catch(() => {})
    return answer
  }

  async function ready() {
    const hello = await ask('ready', {})
    words.cancel = CANCEL[hello.language] ?? CANCEL.en
    return hello
  }

  // The sandbox blocks window.confirm, so the question is an element of this page: true for the
  // button that says yes, false for the other one and Esc. It takes the place of a hasty click,
  // not of a permission: what an account may do is set in its form and checked by the device.
  function confirm(question, { ok = words.ok, cancel = words.cancel } = {}) {
    return new Promise(resolve => {
      const box = document.createElement('dialog'), text = document.createElement('p')
      const row = document.createElement('div')
      let yes = false
      box.className = 'sumi-confirm'
      text.id = 'sumi-question'
      text.textContent = question
      box.setAttribute('aria-labelledby', text.id)
      for (const [label, value] of [[cancel, false], [ok, true]]) {
        const b = document.createElement('button')
        b.type = 'button'
        b.textContent = label
        if (value) b.className = 'primary'
        b.addEventListener('click', () => {
          yes = value
          box.close()
        })
        row.append(b)
      }
      box.append(text, row)
      box.addEventListener('close', () => {
        box.remove()
        resolve(yes)
      })
      document.body.append(box)
      box.showModal()
    })
  }

  Object.defineProperty(window, 'sumi', { value: Object.freeze({
    ready,
    service: (action, arg = '') => queued('service', { action: String(action), arg: String(arg) }),
    receive: ({ profile, folder = '', name, size }) => queued('receive', { profile, folder, name, size }),
    send: ({ profile, folder = '' }) => queued('send', { profile, folder }),
    account: () => ask('account', {}),
    unsaved: on => ask('unsaved', { value: !!on }),
    confirm: (question, answers) => confirm(String(question), answers),
  }) })
})()
