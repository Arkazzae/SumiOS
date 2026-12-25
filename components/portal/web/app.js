// Starts the page: the pairing screen without a session, the desktop with one.
import { get, onSessionLost } from './api.js'
import { setLanguage } from './i18n.js'
import { showPairing } from './pair.js'
import { showDesk, hideDesk } from './desk.js'
import { loadExtensions } from './extensions.js'

const root = document.getElementById('root')

async function start() {
  let hello = null
  try { hello = await get('/api/hello') } catch {}
  setLanguage(hello?.language ?? (navigator.language.startsWith('pl') ? 'pl' : navigator.language.startsWith('ru') ? 'ru' : 'en'))
  if (hello?.paired) await desk()
  else pair()
}

function pair() {
  hideDesk()
  showPairing(root, desk)
}

// The windows the apps brought are asked for once paired, before the desktop shows them.
async function desk() {
  await loadExtensions()
  showDesk(root, logout)
}

function logout() {
  pair()
}

onSessionLost(() => { if (!document.querySelector('.pair')) pair() })
start()
