// What the device says about itself, asked again every 15 s, and its clock in between.
import { ApiError, get, post } from './api.js'

export const device = { status: null, skew: 0 }
const listeners = new Set()
let ticking = null

export const onStatus = f => { listeners.add(f); return () => listeners.delete(f) }

// The device's local time as UTC seconds, the way its card writes times.
export const localNow = () => device.status
  ? Date.now() / 1000 + device.skew + device.status.zone * 60
  : Date.now() / 1000 - new Date().getTimezoneOffset() * 60

// The device says how far its zone is from UTC today. When the computer is in the same place it
// also knows the summer time of other days.
export function zoneAt(minute) {
  const here = -new Date().getTimezoneOffset(), set = device.status?.zone ?? here
  return set === here ? -new Date(minute * 6e4).getTimezoneOffset() : set
}

// Over Wi-Fi others in the network can read along. The device then refuses passwords and keys, but
// only once they have travelled, so the page keeps them back itself. It asks anew each time: the
// name sumi.local may have led to the cable when the page was opened.
export async function needCable() {
  const { usb } = await get('/api/status')
  if (usb !== true) throw new ApiError(403, { error: 'cable' })
}
export const overWifi = () => !!device.status && device.status.usb !== true

export async function refresh(timer) {
  try {
    const s = await get('/api/status', timer)
    device.status = s
    device.skew = s.time ? s.time - Date.now() / 1000 : 0 // A device without a clock says 0.
    for (const f of listeners) f(s)
  } catch {}
}

// The computer's clock, once a page: the device takes it when its own is not set, or wrong and
// allowed to follow.
async function offerTime() {
  await refresh()
  if (!device.status || (device.status.time && Math.abs(device.skew) < 1.5)) return
  try {
    const now = Date.now()
    const { taken } = await post(`/api/time?utc=${Math.floor(now / 1000)}&ms=${now % 1000}`)
    if (taken) await refresh()
  } catch {}
}

export function startStatus() {
  stopStatus()
  offerTime()
  ticking = setInterval(() => refresh(true), 15000)
}
export function stopStatus() {
  clearInterval(ticking)
  ticking = null
}

// Things the windows changed on the card, so that the widgets can look again.
const cardListeners = new Set()
export const onCardChange = f => { cardListeners.add(f); return () => cardListeners.delete(f) }
export const cardChanged = folder => { for (const f of cardListeners) f(folder) }
