// The page: one button that downloads the full image, checks it and writes it from address 0.
import texts from './texts.js'
import { md5 } from './md5.js'
import {
  canFlash, isPublished, languages, megabytes, percent, pickLanguage, releasePage, show, trouble,
} from './page.js'

const $ = id => document.getElementById(id)
const params = new URLSearchParams(location.search)

// Private windows may refuse storage, and the page works without it.
const stored = {
  get() { try { return localStorage.getItem('language') } catch { return null } },
  set(lang) { try { localStorage.setItem('language', lang) } catch { /* only not remembered */ } },
}

let lang = pickLanguage(params.get('lang') || stored.get(), navigator.languages)
let release
let values = {}
let hrefs = {}

function render() {
  show(document, lang, values, hrefs)
  const others = languages.filter(l => l !== lang).map(l => {
    const button = document.createElement('button')
    button.type = 'button'
    button.lang = l
    button.textContent = texts[l].name
    button.addEventListener('click', () => {
      lang = l
      stored.set(l)
      render()
    })
    return button
  })
  $('languages').replaceChildren(...others)
}

// The state decides what is visible: idle, busy, done, failed or unsupported.
function state(name, text, more = {}) {
  document.body.dataset.state = name
  Object.assign(values, more)
  $('install').disabled = name === 'busy'
  if (text) $('status').dataset.text = text
  else {
    delete $('status').dataset.text
    $('status').textContent = ''
  }
  const shown = 'percent' in more ? more.percent : null
  $('bar').hidden = shown === null
  if (shown !== null) {
    $('bar').setAttribute('aria-valuenow', shown)
    $('bar').firstElementChild.style.width = `${shown}%`
  }
  render()
}

const terminal = {
  clean() { $('log').textContent = '' },
  writeLine(line) { $('log').textContent += `${line}\n` },
  write(text) { $('log').textContent += text },
}

async function download() {
  const response = await fetch(release.file)
  if (!response.ok) throw new Error(`HTTP ${response.status}`)
  const image = new Uint8Array(release.size)
  const reader = response.body.getReader()
  let at = 0
  for (;;) {
    const { done, value } = await reader.read()
    if (done) break
    if (at + value.length > image.length) throw new Error('longer than published')
    image.set(value, at)
    at += value.length
    state('busy', 'download', { percent: percent(at, image.length) })
  }
  return image.subarray(0, at)
}

// A port whose device restarted may never finish closing, and the page must not wait for it.
async function close(transport) {
  const gone = new Promise(done => setTimeout(done, 2000))
  try { await Promise.race([transport.disconnect(), gone]) } catch { /* the port is gone */ }
}

function failed(key) {
  window.onbeforeunload = null
  if (key) state('failed', key)
  else state('idle', null)
}

async function install() {
  $('details').hidden = false
  terminal.clean()
  state('busy', 'choose')
  // The port first: the browser asks only within a click, and a download takes longer than that.
  let port
  try {
    port = await navigator.serial.requestPort()
  } catch (error) {
    return failed(trouble(error, 'port'))
  }
  window.onbeforeunload = () => true

  let image
  try {
    image = await download()
  } catch (error) {
    terminal.writeLine(String(error))
    return failed(trouble(error, 'download'))
  }
  state('busy', 'check')
  if (!(await isPublished(image, release))) return failed('badDownload')

  state('busy', 'connect')
  let transport, loader
  try {
    const { ESPLoader, Transport } = await import('./vendor/esptool-js.js')
    transport = new Transport(port, false)
    // Both rates the same, so the loader never switches: over the chip's own USB they mean nothing.
    loader = new ESPLoader({ transport, baudrate: 115200, romBaudrate: 115200, terminal })
    await loader.main()
  } catch (error) {
    terminal.writeLine(String(error))
    if (transport) await close(transport)
    return failed(trouble(error, 'connect'))
  }
  if (loader.chip.CHIP_NAME !== 'ESP32-S3') {
    await close(transport)
    return failed('wrongChip')
  }

  try {
    await loader.writeFlash({
      fileArray: [{ data: image, address: 0 }],
      // keep: the image already says how its flash works, and anything else would change its
      // first bytes after they were checked.
      flashSize: 'keep',
      flashMode: 'keep',
      flashFreq: 'keep',
      eraseAll: false,
      compress: true,
      reportProgress: (file, written, total) => {
        if (written < total) state('busy', 'write', { percent: percent(written, total) })
        else state('busy', 'verify', { percent: 100 })
      },
      calculateMD5Hash: md5,
    })
  } catch (error) {
    terminal.writeLine(String(error))
    await close(transport)
    return failed(trouble(error, 'write'))
  }
  // The image is written and checked. If the restart does not come, the person's own reset does it.
  try {
    await loader.after('hard_reset')
  } catch (error) {
    terminal.writeLine(String(error))
  }
  await close(transport)
  window.onbeforeunload = null
  state('done', 'done')
}

async function start() {
  // The words first, so a slow release.json does not leave the page empty.
  render()
  release = await (await fetch('release.json', { cache: 'no-cache' })).json()
  const page = releasePage(release.repository, release.version)
  values = { version: release.version, size: megabytes(release.size) }
  hrefs = {
    changes: [page],
    other: [page],
    unsupported: [page],
    footer: [`https://github.com/${release.repository}`, 'licences.txt'],
  }
  if (!canFlash(navigator)) return state('unsupported', null)
  $('install').addEventListener('click', install)
  state('idle', null)
}

start()
