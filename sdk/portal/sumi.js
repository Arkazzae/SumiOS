// The bridge between an app's Portal window and the Portal, as window.sumi.
// The window runs in a sandbox with no address of its own. It reaches the device only
// through these calls, and the Portal checks each one against the app's portal.json.
//
//   const hello = await sumi.ready()        // { id, version, language }
//   const text = await sumi.service('list', '0')
//   sumi.account()                          // the Portal's own form for the app's account
//
// A refused or failed call rejects with an Error whose `word` says why: denied, too-large,
// busy, https, closed or failed. A device error also has the device's `code`.
(() => {
  'use strict'
  const waiting = new Map()
  let next = 1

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

  Object.defineProperty(window, 'sumi', { value: Object.freeze({
    ready: () => ask('ready', {}),
    service: (action, arg = '') => ask('service', { action: String(action), arg: String(arg) }),
    account: () => ask('account', {}),
  }) })
})()
