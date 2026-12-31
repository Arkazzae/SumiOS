// The look of the desktop: dark or light, the wallpaper, and the accent, which by default takes
// its hue from the wallpaper. It belongs to the browser, so it is kept there and not on the card.
import { decode, PALETTE, W, H } from './bmp.js'
import { h } from './dom.js'
import { pixels, WALLS } from './walls.js'

const storage = 'sumios.look'
export const look = { mode: 'dark', accent: 'auto', wall: 'space', tiles: true, hideDock: false }
export const walls = Object.keys(WALLS)
// Hue and strength in OKLCH. The mode sets the lightness, so that text on the accent can be read.
export const ACCENTS = { teal: [208, .105], blue: [255, .12], pink: [350, .12], red: [25, .13],
  orange: [58, .12], yellow: [92, .13], green: [148, .12], grey: [250, .012] }

if (typeof localStorage !== 'undefined') {
  try {
    const saved = JSON.parse(localStorage.getItem(storage)) || {}
    if (saved.mode === 'light') look.mode = 'light'
    if (Object.hasOwn(ACCENTS, saved.accent ?? '')) look.accent = saved.accent
    if (Object.hasOwn(WALLS, saved.wall ?? '') || String(saved.wall).startsWith('/drawings/')) look.wall = saved.wall
    if (saved.tiles === false) look.tiles = false
    if (saved.hideDock === true) look.hideDock = true
  } catch { /* Storage may be disabled, or hold something else. */ }
}

// --- Colours ---

const probe = () => {
  const canvas = document.createElement('canvas')
  return canvas.getContext('2d', { willReadFrequently: true })
}
// The accent as #RRGGBB, so that an older browser gets a colour it knows.
function shade([hue, strength], dark) {
  const g = probe()
  g.fillStyle = dark ? '#62D2E2' : '#00758A'
  g.fillStyle = `oklch(${dark ? .81 : .5} ${dark ? strength : strength * .9} ${hue})`
  g.fillRect(0, 0, 1, 1)
  return '#' + [...g.getImageData(0, 0, 1, 1).data].slice(0, 3).map(v => v.toString(16).padStart(2, '0')).join('')
}
const light = v => (v /= 255) <= .04045 ? v / 12.92 : ((v + .055) / 1.055) ** 2.4
export function brightness(colour) {
  const [r, g, b] = [1, 3, 5].map(i => light(parseInt(colour.slice(i, i + 2), 16)))
  return .2126 * r + .7152 * g + .0722 * b
}

// The hue most of a picture has, weighed by how strong it is there. Null for a grey one.
function hueOf(picture) {
  const g = probe()
  g.canvas.width = 64
  g.canvas.height = 40
  g.drawImage(picture, 0, 0, 64, 40)
  const { data } = g.getImageData(0, 0, 64, 40)
  const parts = Array.from({ length: 36 }, () => [0, 0, 0])
  let all = 0
  for (let i = 0; i < data.length; i += 4) {
    const [r, y, u] = [light(data[i]), light(data[i + 1]), light(data[i + 2])]
    const l = Math.cbrt(.4122 * r + .5363 * y + .0515 * u), m = Math.cbrt(.2119 * r + .6807 * y + .1074 * u)
    const s = Math.cbrt(.0883 * r + .2817 * y + .63 * u)
    const L = .2105 * l + .7936 * m - .0041 * s, a = 1.978 * l - 2.4286 * m + .4506 * s, b = .0259 * l + .7828 * m - .8087 * s
    const strength = Math.hypot(a, b), weight = strength * Math.min(1, L * 1.6)
    const part = parts[Math.floor((Math.atan2(b, a) / Math.PI * 180 + 360) % 360 / 10)]
    part[0] += weight
    part[1] += a * weight
    part[2] += b * weight
    all += strength
  }
  if (all / 2560 < .012) return null
  const three = parts.map((_, i) => [35, 0, 1].reduce((sum, o) => sum.map((v, j) => v + parts[(i + o) % 36][j]), [0, 0, 0]))
  const [, a, b] = three.reduce((best, one) => one[0] > best[0] ? one : best)
  return (Math.atan2(b, a) / Math.PI * 180 + 360) % 360
}

// --- The wallpaper ---

let drawing = null // { path, canvas } of the drawing from the card that is the wallpaper.
export function drawWall(canvas, id, w, h, dark = look.mode === 'dark') {
  canvas.width = w
  canvas.height = h
  const g = canvas.getContext('2d')
  if (drawing?.path === id) pixels(g, drawing.canvas, w, h)
  else (WALLS[id] ?? WALLS.space)(g, w, h, dark)
}

export const wallpaper = typeof document === 'undefined' ? null
  : h('canvas', { class: 'wall', 'aria-hidden': 'true' })
let shown = ''
function paint() {
  const k = Math.min(2, devicePixelRatio), w = Math.round(innerWidth * k), h = Math.round(innerHeight * k)
  const wall = look.wall[0] !== '/' || drawing?.path === look.wall ? look.wall : 'space'
  const now = [wall, look.mode, w, h].join()
  if (now === shown) return
  shown = now
  drawWall(wallpaper, wall, w, h)
  // Orange clouds take most of the sky over the planet, but its teal is what the eye keeps.
  const hue = wall === 'space' ? 206 : hueOf(wallpaper)
  own = hue === null ? ACCENTS.grey : [hue, .105]
}
let own = [206, .105]

const listeners = new Set()
export const onLook = f => { listeners.add(f); return () => listeners.delete(f) }

export function showLook() {
  paint()
  const root = document.documentElement, dark = look.mode === 'dark'
  const accent = shade(look.accent === 'auto' ? own : ACCENTS[look.accent], dark)
  root.classList.toggle('light', !dark)
  root.style.setProperty('--acc', accent)
  root.style.setProperty('--on', brightness(accent) > .3 ? '#0B0D10' : '#FFFFFF')
  document.querySelector('meta[name=color-scheme]')?.setAttribute('content', look.mode)
  for (const f of listeners) f(look)
}
export const autoAccent = () => shade(own, look.mode === 'dark')
export const accentOf = name => shade(ACCENTS[name], look.mode === 'dark')

export function setLook(change) {
  Object.assign(look, change)
  try { localStorage.setItem(storage, JSON.stringify(look)) } catch {}
  showLook()
}

export function drawingCanvas(bytes) {
  const canvas = h('canvas', { width: W, height: H }), g = canvas.getContext('2d'), image = g.createImageData(W, H)
  decode(bytes).forEach((p, i) => {
    const c = PALETTE[p]
    image.data.set([c >> 16, c >> 8 & 255, c & 255, 255], i * 4)
  })
  g.putImageData(image, 0, 0)
  return canvas
}

// A drawing can only be read once the browser is paired. Until then, and when it is gone from the
// card, another wallpaper is in its place.
export async function loadDrawing(read) {
  if (look.wall[0] !== '/') return
  try {
    const path = look.wall
    drawing = { path, canvas: drawingCanvas(await read(path)) }
    showLook()
  } catch {}
}
export function useDrawing(path, canvas) {
  drawing = { path, canvas }
  setLook({ wall: path })
}

// While the window changes its size the old picture is stretched, and drawn anew at the end.
let calm
if (wallpaper) addEventListener('resize', () => {
  clearTimeout(calm)
  calm = setTimeout(() => { if (wallpaper.isConnected) showLook() }, 120)
})
