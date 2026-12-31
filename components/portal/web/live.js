// Only a visible Screen window needs a viewer slot on the Cardputer.
import { marked } from './api.js'
import { apply, rgba, W, H } from './codec.js'

// `screen` is on, private while a code or a password is there, or off. Only then it has a picture.
export const live = { state: 'off', screen: 'on', pixels: new Uint16Array(W * H), frames: 0 }
const users = new Set(), others = new Set()
let socket = null, retry = null
const image = typeof ImageData === 'undefined' ? null : new ImageData(W, H)
const shown = image ? new Uint32Array(image.data.buffer) : null

function tell() { for (const u of [...users, ...others]) u(live) }

function frame() {
  const table = rgba()
  for (let i = 0; i < W * H; i++) shown[i] = table[live.pixels[i]]
  live.frames++
  live.state = 'live'
  tell()
}

// Draws the latest picture into a 240 x 135 canvas.
export const draw = canvas => canvas.getContext('2d').putImageData(image, 0, 0)

function open(timer) {
  clearTimeout(retry)
  if (socket || !users.size || document.hidden) return
  live.state = 'connecting'
  tell()
  const ws = new WebSocket(`${location.protocol === 'https:' ? 'wss' : 'ws'}://${location.host}${marked('/api/screen', timer)}`)
  ws.binaryType = 'arraybuffer'
  socket = ws
  ws.onmessage = e => {
    if (socket !== ws) return
    if (typeof e.data === 'string') {
      live.screen = JSON.parse(e.data).screen
      if (live.screen !== 'on') live.state = 'live'
      return tell()
    }
    if (apply(new Uint8Array(e.data), live.pixels) > 0) frame()
  }
  ws.onclose = e => {
    if (socket !== ws) return
    socket = null
    // 1013: somebody else is watching. 1008: the session ended, and the next request finds out.
    live.state = e.code === 1013 ? 'busy' : 'off'
    tell()
    if (users.size && e.code !== 1008) retry = setTimeout(() => open(true), e.code === 1013 ? 15000 : 3000)
  }
}

function close() {
  clearTimeout(retry)
  const ws = socket
  socket = null
  ws?.close()
  live.state = 'off'
  live.screen = 'on'
  live.frames = 0
}

// Follows the picture while a window watches it, without asking for it.
export function peek(f) {
  others.add(f)
  return () => others.delete(f)
}

export function watch(f) {
  users.add(f)
  open()
  f(live)
  return () => {
    users.delete(f)
    if (!users.size) close()
  }
}

export function sendKey(code, held, kind) {
  if (socket?.readyState === 1) socket.send(JSON.stringify({ key: code, held, kind }))
}

// A hidden tab does not use the device's time.
if (typeof document !== 'undefined')
  document.addEventListener('visibilitychange', () => {
    if (document.hidden) {
      close()
      tell()
    } else open()
  })
