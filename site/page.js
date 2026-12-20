// What the page decides without a device: the language, whether the browser can flash, and whether
// a download is the published image. Node can test it without Web Serial.
import texts from './texts.js'

export const languages = Object.keys(texts)

// A language asked for in the address or chosen before wins over the browser's list. Only the
// main part counts, so pl-PL is Polish.
export function pickLanguage(asked, preferred = []) {
  for (const tag of [asked, ...preferred]) {
    const main = String(tag || '').toLowerCase().split('-')[0]
    if (languages.includes(main)) return main
  }
  return 'en'
}

// Web Serial is the only way in. Firefox, Safari and phones do not have it.
export const canFlash = nav => Boolean(nav && 'serial' in nav)

export function format(text, values = {}) {
  return text.replace(/\{(\w+)\}/g, (all, name) => (name in values ? String(values[name]) : all))
}

// Text with [links] as pieces, so a translation can put the link where its grammar wants it.
export function pieces(text, hrefs = []) {
  const out = []
  let link = 0
  for (const part of text.split(/(\[[^\]]+\])/)) {
    if (!part) continue
    if (part.startsWith('[')) out.push({ text: part.slice(1, -1), href: hrefs[link++] })
    else out.push({ text: part })
  }
  return out
}

export const megabytes = bytes => `${Math.round(bytes / 1048576)} MB`

export const percent = (done, total) => (total ? Math.min(100, Math.floor((done * 100) / total)) : 0)

export async function sha256(bytes) {
  const digest = await globalThis.crypto.subtle.digest('SHA-256', bytes)
  return [...new Uint8Array(digest)].map(b => b.toString(16).padStart(2, '0')).join('')
}

// The image must be exactly what release.json describes before a byte of it is written.
export async function isPublished(bytes, release) {
  return bytes.length === release.size && (await sha256(bytes)) === release.sha256
}

export const releasePage = (repository, version) =>
  `https://github.com/${repository}/releases/tag/v${version}`

// Fills every element with data-text from the chosen language. Text goes in as text nodes, never
// as HTML.
export function show(doc, lang, values, hrefs) {
  const words = texts[lang]
  doc.documentElement.lang = lang
  doc.title = words.pageTitle
  for (const el of doc.querySelectorAll('[data-text]')) {
    const text = format(words[el.dataset.text], values)
    el.replaceChildren(...pieces(text, hrefs[el.dataset.text]).map(p => {
      if (!p.href) return doc.createTextNode(p.text)
      const a = doc.createElement('a')
      a.href = p.href
      a.textContent = p.text
      return a
    }))
  }
  for (const el of doc.querySelectorAll('[data-alt]')) el.alt = words[el.dataset.alt]
}

// Map a Web Serial exception or a local check to the corresponding message.
export function trouble(error, stage) {
  const name = error && error.name
  const words = String((error && error.message) || error)
  if (['wrongChip', 'wrongFlash', 'protectedChip', 'badDownload'].includes(words)) return words
  if (stage === 'port' && name === 'NotFoundError') return null
  if (stage === 'download') return 'downloadFailed'
  if (stage === 'connect') {
    if (name === 'InvalidStateError' || name === 'NetworkError' || /already open|access denied/i.test(words)) return 'busy'
    return 'noAnswer'
  }
  return 'writeFailed'
}
