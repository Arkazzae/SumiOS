// Pictures for the mock's /api/screen: the encoder of the contract's groups, a generated picture
// for when no app runs, and the simulator in tools/sim as the source of real pictures.
import { spawn } from 'node:child_process'
import { request } from 'node:http'
import { join } from 'node:path'

export const W = 240, H = 135, GROUP = 16

// The bytes of one group, columns x to x + n - 1 of `pixels` (row after row), in the format that
// comes out smaller.
export function encodeGroup(pixels, x, n) {
  const count = n * H, seq = new Uint16Array(count)
  for (let c = 0; c < n; c++)
    for (let y = 0; y < H; y++) seq[c * H + y] = pixels[y * W + x + c]
  const raw = Buffer.alloc(4 + count * 2)
  raw.set([1, x, n, 0])
  for (let i = 0; i < count; i++) raw.writeUInt16LE(seq[i], 4 + i * 2)
  const runs = [1, x, n, 1]
  const pixel = v => runs.push(v & 255, v >> 8)
  let i = 0
  while (i < count) {
    let same = 1
    while (i + same < count && same < 129 && seq[i + same] === seq[i]) same++
    if (same >= 2) {
      runs.push(126 + same)
      pixel(seq[i])
      i += same
      continue
    }
    // Literal pixels up to the next pair of equal ones, at most 128.
    let end = i + 1
    while (end < count && end - i < 128 && !(end + 1 < count && seq[end] === seq[end + 1])) end++
    runs.push(end - i - 1)
    for (; i < end; i++) pixel(seq[i])
  }
  return runs.length < raw.length ? Buffer.from(runs) : raw
}

const rgb = (r, g, b) => (r >> 3) << 11 | (g >> 2) << 5 | b >> 3

// A picture that shows keys work: a square moved by the arrows, coloured by the last letter, over
// bands that a second hand crosses.
export class TestPicture {
  constructor() {
    this.x = 112
    this.y = 60
    this.colour = rgb(255, 214, 10)
    this.pixels = new Uint16Array(W * H)
  }

  key(code, kind) {
    if (kind !== 'press' && kind !== 'repeat') return
    const step = { 0xF700: [0, -8], 0xF701: [0, 8], 0xF702: [-8, 0], 0xF703: [8, 0] }[code]
    if (step) {
      this.x = Math.max(0, Math.min(W - 16, this.x + step[0]))
      this.y = Math.max(0, Math.min(H - 16, this.y + step[1]))
    } else if (code >= 32) {
      const h = (code * 47) % 360 / 60, f = h - Math.floor(h)
      const parts = [[1, f, 0], [1 - f, 1, 0], [0, 1, f], [0, 1 - f, 1], [f, 0, 1], [1, 0, 1 - f]][Math.floor(h)]
      this.colour = rgb(...parts.map(p => Math.round(p * 255)))
    }
  }

  draw(now) {
    const p = this.pixels, hand = Math.floor(now / 1000) % 60 * 4
    for (let y = 0; y < H; y++)
      for (let x = 0; x < W; x++) {
        const band = (y >> 4) & 7
        p[y * W + x] = x >= hand && x < hand + 4 ? 0xFFFF : rgb(14 + band * 6, 16 + band * 5, 22 + band * 8)
      }
    for (let y = this.y; y < this.y + 16; y++) p.fill(this.colour, y * W + this.x, y * W + this.x + 16)
    return p
  }
}

// Runs tools/sim/sim.mjs for one app as it is, reads its pictures from /stream and sends keys to
// /do, as its own page does. `log(line)` gets everything the simulator and the app say.
export class SimScreen {
  constructor({ root, app, port = 4710, language, log, picture, state }) {
    Object.assign(this, { root, app, port, language, log, picture, state })
    this.queue = Promise.resolve()
    this.child = null
    this.base = null
  }

  start() {
    const child = spawn(process.execPath, [join(this.root, 'tools/sim/sim.mjs'), join(this.root, this.app), String(this.port)],
      { cwd: this.root, stdio: ['ignore', 'pipe', 'pipe'] })
    this.child = child
    const lines = stream => {
      let rest = ''
      stream.on('data', d => {
        const all = (rest + d).split('\n')
        rest = all.pop()
        for (const line of all) {
          const port = /^[a-z0-9_]+: http:\/\/localhost:(\d+)$/.exec(line)
          if (port && !this.base) this.listen(+port[1])
          this.log(line)
        }
      })
    }
    lines(child.stdout)
    lines(child.stderr)
    child.on('error', e => this.log(`the simulator did not start: ${e.message}`))
    child.on('exit', code => {
      this.log(`the simulator stopped: ${code}`)
      this.child = null
      this.state({ open: false })
    })
  }

  // The simulator's own checks want its own Host and Origin.
  headers() {
    return { host: `localhost:${this.port}`, origin: `http://localhost:${this.port}` }
  }

  listen(port) {
    this.port = port
    this.base = port
    const q = request({ host: '127.0.0.1', port, path: '/stream', headers: this.headers() }, res => {
      let buffer = Buffer.alloc(0)
      res.on('data', d => {
        buffer = Buffer.concat([buffer, d])
        while (buffer.length >= 5 && buffer.length >= 5 + buffer.readUInt32LE(1)) {
          const kind = String.fromCharCode(buffer[0]), size = buffer.readUInt32LE(1)
          const body = buffer.subarray(5, 5 + size)
          buffer = buffer.subarray(5 + size)
          if (kind === 'P' && size >= W * H * 2) {
            const pixels = new Uint16Array(W * H)
            for (let i = 0; i < W * H; i++) pixels[i] = body.readUInt16LE(i * 2)
            this.picture(pixels)
          } else if (kind === 'J') {
            try { this.state(JSON.parse(body)) } catch {}
          }
        }
      })
      res.on('end', () => { this.base = null })
    })
    q.on('error', e => this.log(`the simulator's stream failed: ${e.message}`))
    q.end()
    if (this.language) this.command(`language ${this.language}`)
  }

  // Commands go one after another, so that a release never overtakes its press.
  command(line) {
    if (!this.base) return
    this.queue = this.queue.then(() => new Promise(done => {
      const q = request({ host: '127.0.0.1', port: this.port, path: '/do', method: 'POST', headers: this.headers() },
        res => { res.resume(); res.on('end', done) })
      q.on('error', done)
      q.end(line)
    }))
  }

  // The simulator repeats held keys itself, like the device, so repeats from the browser are dropped.
  key(code, held, kind) {
    if (kind === 'press') this.command(`key ${code} ${held} 0`)
    else if (kind === 'release') this.command(`key ${code} ${held} 2`)
  }

  stop() {
    this.child?.kill('SIGTERM')
  }
}
