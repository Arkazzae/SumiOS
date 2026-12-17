// Starts the page: the pairing screen without a session, the desktop with one.
import { get, onSessionLost } from './api.js'
import { setLanguage } from './i18n.js'
import { showPairing } from './pair.js'
import { showDesk, hideDesk } from './desk.js'

const root = document.getElementById('root')

async function start() {
  let hello = null
  try { hello = await get('/api/hello') } catch {}
  setLanguage(hello?.language ?? (navigator.language.startsWith('pl') ? 'pl' : 'en'))
  if (hello?.paired) showDesk(root, logout)
  else pair()
}

function pair() {
  hideDesk()
  showPairing(root, () => showDesk(root, logout))
}

function logout() {
  pair()
}

onSessionLost(() => { if (!document.querySelector('.pair')) pair() })
start()
