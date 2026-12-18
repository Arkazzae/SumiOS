// The least of WebSocket (RFC 6455) the mock and its tests need: the handshake, frames of any
// size, text, binary, ping and close. Fragmented messages are joined; extensions are never agreed.
import { createHash, randomBytes } from 'node:crypto'
import { request } from 'node:http'

const GUID = '258EAFA5-E914-47DA-95CA-C5AB0DC85B11'
export const accept = key => createHash('sha1').update(key + GUID).digest('base64')

export function frame(opcode, payload, mask = false) {
  const data = Buffer.isBuffer(payload) ? payload : Buffer.from(payload)
  const n = data.length
  const head = [0x80 | opcode]
  const bit = mask ? 0x80 : 0
  if (n < 126) head.push(bit | n)
  else if (n < 65536) head.push(bit | 126, n >> 8, n & 255)
  else {
    head.push(bit | 127, 0, 0, 0, 0)
    head.push(n >>> 24 & 255, n >> 16 & 255, n >> 8 & 255, n & 255)
  }
  if (!mask) return Buffer.concat([Buffer.from(head), data])
  const key = randomBytes(4), body = Buffer.alloc(n)
  for (let i = 0; i < n; i++) body[i] = data[i] ^ key[i & 3]
  return Buffer.concat([Buffer.from(head), key, body])
}

// One end of a connection. `onMessage(data, binary)` gets whole messages; `onClose(code)` once.
class Socket {
  constructor(socket, masked, head) {
    this.socket = socket
    this.masked = masked // Clients mask what they send; servers do not.
    this.buffer = head?.length ? Buffer.from(head) : Buffer.alloc(0)
    this.parts = []
    this.closed = false
    this.waiting = [] // Messages that came before anybody listened.
    this.listener = null
    this.closer = null
    this.code = null
    socket.setNoDelay(true)
    socket.on('data', d => this.read(d))
    socket.on('close', () => this.ended(1006))
    socket.on('error', () => this.ended(1006))
    if (this.buffer.length) queueMicrotask(() => this.read(Buffer.alloc(0)))
  }

  get backlog() { return this.socket.writableLength }

  get onMessage() { return this.listener }
  set onMessage(f) {
    this.listener = f
    for (const m of this.waiting.splice(0)) f(...m)
  }

  get onClose() { return this.closer }
  set onClose(f) {
    this.closer = f
    if (this.code !== null) f(this.code)
  }

  deliver(data, binary) {
    if (this.listener) this.listener(data, binary)
    else this.waiting.push([data, binary])
  }

  read(data) {
    this.buffer = Buffer.concat([this.buffer, data])
    for (;;) {
      const b = this.buffer
      if (b.length < 2) return
      const fin = b[0] & 0x80, opcode = b[0] & 15, masked = b[1] & 0x80
      let n = b[1] & 127, at = 2
      if (n === 126) {
        if (b.length < 4) return
        n = b.readUInt16BE(2)
        at = 4
      } else if (n === 127) {
        if (b.length < 10) return
        n = Number(b.readBigUInt64BE(2))
        at = 10
      }
      if (n > 64 << 20) return this.close(1009)
      const key = masked ? b.subarray(at, at + 4) : null
      if (masked) at += 4
      if (b.length < at + n) return
      const payload = Buffer.from(b.subarray(at, at + n))
      if (key) for (let i = 0; i < n; i++) payload[i] ^= key[i & 3]
      this.buffer = b.subarray(at + n)
      if (opcode === 8) {
        const code = n >= 2 ? payload.readUInt16BE(0) : 1005
        if (!this.closing) this.send(8, n >= 2 ? payload.subarray(0, 2) : Buffer.alloc(0))
        this.ended(code)
        this.socket.end()
        return
      }
      if (opcode === 9) {
        this.send(10, payload)
        continue
      }
      if (opcode === 10) continue
      if (opcode === 1 || opcode === 2) this.kind = opcode
      this.parts.push(payload)
      if (fin) {
        const whole = Buffer.concat(this.parts)
        this.parts = []
        this.deliver(this.kind === 2 ? whole : whole.toString('utf8'), this.kind === 2)
      }
    }
  }

  send(opcode, payload) {
    if (this.closed || this.socket.destroyed) return false
    return this.socket.write(frame(opcode, payload, this.masked))
  }

  text(s) { return this.send(1, s) }
  binary(b) { return this.send(2, b) }

  close(code = 1000) {
    if (this.closed || this.closing) return
    this.closing = true
    const body = Buffer.alloc(2)
    body.writeUInt16BE(code)
    this.send(8, body)
    this.ended(code)
    setTimeout(() => this.socket.destroy(), 1000).unref()
  }

  ended(code) {
    if (this.closed) return
    this.closed = true
    this.code = code
    this.closer?.(code)
  }
}

// Completes the handshake of an upgrade request and returns the server end.
export function acceptSocket(req, socket, head) {
  const key = req.headers['sec-websocket-key']
  socket.write('HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n' +
    `Sec-WebSocket-Accept: ${accept(key)}\r\n\r\n`)
  return new Socket(socket, false, head)
}

// A client for the tests. Resolves with the open socket, or with {status, body} when the server
// answers the upgrade with a plain HTTP response.
export function connect(port, path, headers = {}) {
  return new Promise((done, fail) => {
    const key = randomBytes(16).toString('base64')
    const q = request({
      host: '127.0.0.1', port, path,
      headers: { Connection: 'Upgrade', Upgrade: 'websocket', 'Sec-WebSocket-Version': '13',
        'Sec-WebSocket-Key': key, ...headers },
    })
    q.on('upgrade', (res, socket, head) => {
      if (res.headers['sec-websocket-accept'] !== accept(key)) return fail(new Error('bad accept'))
      done(new Socket(socket, true, head))
    })
    q.on('response', res => {
      let body = ''
      res.on('data', d => { body += d })
      res.on('end', () => done({ status: res.statusCode, headers: res.headers, body }))
    })
    q.on('error', fail)
    q.end()
  })
}
