// What the device says about itself, asked again every 15 s, and its clock in between.
import { get } from './api.js'

export const device = { status: null, skew: 0 }
const listeners = new Set()
let timer = null

export const onStatus = f => { listeners.add(f); return () => listeners.delete(f) }

// The device's local time as UTC seconds, the way its card writes times.
export const localNow = () => device.status
  ? Date.now() / 1000 + device.skew + device.status.zone * 60
  : Date.now() / 1000 - new Date().getTimezoneOffset() * 60

export async function refresh() {
  try {
    const s = await get('/api/status')
    device.status = s
    device.skew = s.time ? s.time - Date.now() / 1000 : 0 // A device without a clock says 0.
    for (const f of listeners) f(s)
  } catch {}
}

export function startStatus() {
  stopStatus()
  refresh()
  timer = setInterval(refresh, 15000)
}
export function stopStatus() {
  clearInterval(timer)
  timer = null
}

// Things the windows changed on the card, so that the widgets can look again.
const cardListeners = new Set()
export const onCardChange = f => { cardListeners.add(f); return () => cardListeners.delete(f) }
export const cardChanged = folder => { for (const f of cardListeners) f(folder) }
