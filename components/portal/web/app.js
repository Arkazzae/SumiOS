// Starts the page: the pairing screen without a session, the desktop with one.
import { get, onSessionLost } from './api.js'
import { language, setLanguage } from './i18n.js'
import { showPairing } from './pair.js'
import { showDesk, hideDesk } from './desk.js'
import { loadExtensions } from './extensions.js'
import { showLook } from './look.js'

const root = document.getElementById('root')
let usb = true

async function start() {
  let hello = null
  try { hello = await get('/api/hello') } catch {}
  usb = hello?.usb !== false // Only over Wi-Fi it says so.
  await setLanguage(hello?.language ?? navigator.language.slice(0, 2))
  document.documentElement.lang = language()
  if (hello?.paired) await desk()
  else pair()
}

function pair() {
  hideDesk()
  showPairing(root, desk, usb)
}

// The windows the apps brought are asked for once paired, before the desktop shows them.
async function desk() {
  await loadExtensions()
  showDesk(root, logout)
}

function logout() {
  pair()
}

showLook()
onSessionLost(() => { if (!document.querySelector('.pair')) pair() })
start()
