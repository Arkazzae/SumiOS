// The page: one button that downloads the full image, checks it and writes it from address 0.
import texts from './texts.js'
import { installImage } from './rom.js'
import {
  canFlash, languages, megabytes, percent, pickLanguage, releasePage, show, trouble,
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

// The state decides what is visible: idle, busy, done, failed, unsupported or none, without a
// published version.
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
}

async function download() {
  const response = await fetch(release.file)
  if (!response.ok) throw new Error(`HTTP ${response.status}`)
  if (release.size !== 8 * 1024 * 1024) throw new Error('badDownload')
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
  let stage = 'download'
  try {
    await installImage(port, image, release, (step, percent) => {
      stage = step === 'connect' ? 'connect' : 'write'
      state('busy', step, percent === undefined ? {} : { percent })
    }, terminal.writeLine)
  } catch (error) {
    terminal.writeLine(String(error))
    return failed(trouble(error, stage))
  }
  window.onbeforeunload = null
  state('done', 'done')
}

async function start() {
  // The words first, so a slow release.json does not leave the page empty.
  render()
  release = await (await fetch('release.json', { cache: 'no-cache' })).json()
  const home = `https://github.com/${release.repository}`
  if (!release.version) {
    hrefs = { footer: [home, `${home}/blob/main/LICENSE`] }
    return state('none', null)
  }
  const page = releasePage(release.repository, release.version)
  values = { version: release.version, size: megabytes(release.size) }
  hrefs = {
    changes: [page],
    other: [page],
    unsupported: [page],
    footer: [home, 'licences.txt'],
  }
  if (!canFlash(navigator)) return state('unsupported', null)
  $('install').addEventListener('click', install)
  state('idle', null)
}

start()
