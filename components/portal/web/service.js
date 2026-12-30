// Calls to the services on the device. No upstream URL is fetched by the browser.
import { request } from './api.js'
import { needCable } from './device.js'
import { h } from './dom.js'

export const el = (cls, ...kids) => h('div', { class: cls }, ...kids)
export const button = (text, run, cls = '') => h('button', { type: 'button', class: cls, onClick: run }, text)
export const label = (text, cls = '') => h('span', { class: cls, text })
export const rows = s => s ? s.replace(/\n$/, '').split('\n').map(line => line.split('\t')) : []

const api = body => request('POST', '/api/service', { body })
const sleep = n => new Promise(resolve => setTimeout(resolve, n))
let queue = Promise.resolve()

// Actions that carry nothing typed, as http.c on the device lists them. `agree` may.
const PLAIN = ['settings', 'keys', 'drop', 'access', 'fields', 'withdraw', 'forget', 'tidy', 'agree']
const typed = (action, arg = '') => !PLAIN.includes(action) || (action === 'agree' && /\n[^]/.test(arg))

// A second window queues locally. A rejected or ambiguous write is never replayed.
// The answer is text, or a Uint8Array when the caller asks for `binary`.
export function call(id, action, arg, alive, binary = false) {
  async function operation() {
    if (!alive()) throw Error('closed')
    if (typed(action, arg)) await needCable()
    let res = await api([id, action, arg ?? ''].join('\n'))
    if (res.status === 202) {
      const ticket = await res.text()
      if (!/^[\da-f]{16}$/.test(ticket)) throw Error('ticket')
      const until = Date.now() + (id === 'ftp' ? 320000 : 80000)
      for (let i = 0; res.status === 202; i++) {
        await sleep(Math.min(110 + 70 * i, 650))
        if (!alive() || Date.now() > until) {
          await api('cancel\n' + ticket).catch(() => {})
          throw Error('cancel')
        }
        res = await api('poll\n' + ticket)
      }
    }
    return binary ? new Uint8Array(await res.arrayBuffer()) : res.text()
  }
  const task = queue.then(operation)
  queue = task.catch(() => {})
  return task
}
