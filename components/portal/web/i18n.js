// The device chooses the language. Both dictionaries ship in this module.
import { PL, EN } from '../text/load.mjs'
export { PL, EN }

let lang = 'pl'
export const language = () => lang
export function setLanguage(l) {
  lang = l === 'en' ? 'en' : 'pl'
  document.documentElement.lang = lang
}
export const locale = () => (lang === 'en' ? 'en-GB' : 'pl-PL')
// Searches in all the desktop apps accept input without Polish accents.
export const fold = s => s.toLowerCase().replaceAll('ł', 'l').normalize('NFD').replace(/\p{M}/gu, '')

// Names and account hints of the apps that bring their own Portal window, by language. An app
// never takes a key the dictionaries already have.
const apps = new Map()
export function nameApp(id, { name, names = {}, help = {} }) {
  const keys = [id, 'net_' + id]
  if (keys.some(key => Object.hasOwn(PL, key) || Object.hasOwn(EN, key))) return false
  apps.set(id, { en: names.en || name, pl: names.pl || name })
  apps.set('net_' + id, { en: help.en || help.pl || '', pl: help.pl || help.en || '' })
  return true
}

export function t(key, vars = {}) {
  if (apps.has(key)) return apps.get(key)[lang]
  let s = (lang === 'en' ? EN : PL)[key] ?? PL[key] ?? key
  if (typeof s === 'object' && !Array.isArray(s) && 'n' in vars)
    s = s[new Intl.PluralRules(locale()).select(vars.n)] ?? s.other
  if (typeof s !== 'string') return s
  return s.replace(/\{(\w+)\}/g, (_, k) => vars[k] ?? '')
}

// The message for an error from the API.
export function errorText(e) {
  if (e.word === 'path' && e.status === 403) return t('e_path403')
  const key = 'e_' + e.word
  return (lang === 'en' ? EN : PL)[key] ? t(key) : t('e_other', { word: e.word })
}

// --- Numbers and times ---

export function size(bytes) {
  const units = ['B', 'KB', 'MB', 'GB', 'TB']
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
