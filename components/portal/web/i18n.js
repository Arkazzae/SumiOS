// The device chooses the language. This module ships with the English texts, which stand in for a
// missing one, and setLanguage() fetches the others.
import { EN, LANGUAGES } from '../text/load.mjs'
export { EN, LANGUAGES }

let lang = 'en', texts = EN
export const language = () => lang
export const locale = () => LANGUAGES[lang].locale

async function fetchTexts(l) {
  for (let left = 3; ; left--) {
    try {
      const res = await fetch(`/text/${l}.json`)
      if (res.ok) return await res.json()
    } catch {}
    if (left === 1) return null
    await new Promise(done => setTimeout(done, 300))
  }
}

// Tests in Node give the texts themselves.
export async function setLanguage(l, given) {
  const known = Object.hasOwn(LANGUAGES, l) && l !== 'en'
  const got = known ? given ?? await fetchTexts(l) : null
  lang = got ? l : 'en'
  texts = got ?? EN
}

// Searches in all the desktop apps ignore case and accents, so ё is е. й is a letter of its own.
export const fold = s => s.toLowerCase().replaceAll('ł', 'l').normalize('NFD')
  .replace(/(и\u0306)|\p{M}/gu, '$1').normalize('NFC')

// Names and account hints of the apps that bring their own Portal window, by language. An app
// never takes a key the dictionaries already have.
const apps = new Map()
export function nameApp(id, { name, names = {}, help = {} }) {
  const keys = [id, 'net_' + id]
  if (keys.some(key => Object.hasOwn(EN, key))) return false
  apps.set(id, l => names[l] || names.en || name)
  apps.set('net_' + id, l => help[l] || help.en || Object.values(help).find(Boolean) || '')
  return true
}

export function t(key, vars = {}) {
  if (apps.has(key)) return apps.get(key)(lang)
  let s = texts[key] ?? EN[key] ?? key
  if (typeof s === 'object' && !Array.isArray(s) && 'n' in vars)
    s = s[new Intl.PluralRules(locale()).select(vars.n)] ?? s.other
  if (typeof s !== 'string') return s
  return s.replace(/\{(\w+)\}/g, (_, k) => vars[k] ?? '')
}

// The message for an error from the API.
export function errorText(e) {
  if (e.word === 'path' && e.status === 403) return t('e_path403')
  if (e.status === 507) return t('e_memory')
  const key = 'e_' + e.word
  return EN[key] ? t(key) : t('e_other', { word: e.word })
}

// --- Numbers and times ---

export function size(bytes) {
  const units = t('sizeUnits')
  let i = 0, n = bytes
  while (n >= 1024 && i < units.length - 1) {
    n /= 1024
    i++
  }
  const digits = i === 0 || n >= 100 ? 0 : 1
  return `${new Intl.NumberFormat(locale(), { maximumFractionDigits: digits }).format(n)} ${units[i]}`
}

// Card times and the device's clock are local wall-clock time written as UTC seconds, so they are
// shown with the UTC zone, and "today" is the device's today.
const fmt = (options, s) => new Intl.DateTimeFormat(locale(), { timeZone: 'UTC', ...options }).format(new Date(s * 1000))
export const clock = s => fmt({ hour: '2-digit', minute: '2-digit', hourCycle: 'h23' }, s)
export const shortDate = s => fmt({ weekday: 'short', day: 'numeric', month: 'short' }, s)
export const longDate = s => fmt({ weekday: 'long', day: 'numeric', month: 'long' }, s)

export function when(s, today) {
  if (!s) return ''
  const day = Math.floor(s / 86400), now = Math.floor(today / 86400)
  if (day === now) return t('today', { time: clock(s) })
  if (day === now - 1) return t('yesterday', { time: clock(s) })
  const sameYear = new Date(s * 1000).getUTCFullYear() === new Date(today * 1000).getUTCFullYear()
  return fmt(sameYear ? { day: 'numeric', month: 'short' } : { day: 'numeric', month: 'short', year: 'numeric' }, s)
}

export function zoneName(minutes) {
  const sign = minutes < 0 ? '-' : '+', m = Math.abs(minutes)
  return `UTC${sign}${Math.floor(m / 60)}${m % 60 ? ':' + String(m % 60).padStart(2, '0') : ''}`
}
