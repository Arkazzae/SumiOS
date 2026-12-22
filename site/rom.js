// The ESP32-S3 mask ROM on USB Serial/JTAG. All addresses, sizes and
// commands are fixed here. Neither a release nor a device supplies code
// for the host to run. The two transfers cover the complete 8 MiB image.
import { md5 } from './md5.js'
import { isPublished } from './page.js'

const FLASH = 8 * 1024 * 1024
const BLOCK = 1024
const SECTOR = 4096
const PREFIX = 65536
const SYNC = 8
const END = 0xc0
const ESC = 0xdb
const delay = ms => new Promise(resolve => setTimeout(resolve, ms))

function words(...values) {
  const b = new Uint8Array(4 * values.length)
  const v = new DataView(b.buffer)
  values.forEach((w, index) => v.setUint32(index * 4, w, true))
  return b
}

function frame(op, data, checksum = 0) {
  const header = words((data.length << 16) | (op << 8), checksum)
  const out = new Uint8Array(2 + (data.length + 8) * 2)
  let pos = 0
  out[pos++] = END
  for (const part of [header, data]) {
    for (const byte of part) {
      if (byte === END || byte === ESC) {
        out[pos++] = ESC
        out[pos++] = byte === END ? 0xdc : 0xdd
      } else {
        out[pos++] = byte
      }
    }
  }
  out[pos++] = END
  return out.subarray(0, pos)
}

async function bounded(promise, ms) {
  let timer
  try {
    return await Promise.race([promise, new Promise((_, reject) => {
      timer = setTimeout(() => reject(new Error('USB timeout')), ms)
    })])
  } finally {
    clearTimeout(timer)
  }
}

class Rom {
  constructor(port) {
    this.port = port
    this.buffer = new Uint8Array()
    this.pos = 0
  }

  async signals(dtr, rts, wait) {
    await bounded(this.port.setSignals({ dataTerminalReady: dtr, requestToSend: rts }), 2000)
    if (wait) await delay(wait)
  }

  async send(op, data, checksum) {
    await bounded(this.writer.write(frame(op, data, checksum)), 5000)
  }

  // A read can end halfway through an escape or contain all eight SYNC
  // responses. Preserve the unread tail, including across command boundaries.
  async reply(op, size, timeout = 3000) {
    const until = performance.now() + timeout
    const raw = new Uint8Array(8 + size + 4)
    let started = false, escaped = false, n = 0, skipped = 0
    for (;;) {
      if (this.pos === this.buffer.length) {
        const left = until - performance.now()
        if (left <= 0) throw new Error('ROM reply timeout')
        const { value, done } = await bounded(this.reader.read(), left)
        if (done) throw new Error('USB disconnected')
        this.buffer = value
        this.pos = 0
        continue
      }
      let b = this.buffer[this.pos++]
      if (!started) {
        if (b === END) started = true
        else if (op !== SYNC || ++skipped > 4096) throw new Error('Missing ROM frame')
        continue
      }
      if (escaped) {
        if (b !== 0xdc && b !== 0xdd) throw new Error('Bad ROM escape')
        b = b === 0xdc ? END : ESC
        escaped = false
      } else if (b === ESC) {
        escaped = true
        continue
      } else if (b === END) {
        break
      }
      if (n === raw.length) throw new Error('Oversized ROM reply')
      raw[n++] = b
    }
    const v = new DataView(raw.buffer)
    if (n !== raw.length || raw[0] !== 1 || raw[1] !== op || v.getUint16(2, true) !== size + 4)
      throw new Error(`Unexpected ROM reply for command ${op}`)
    if (raw[n - 4] !== 0) throw new Error(`ROM rejected command ${op} (${raw[n - 3]})`)
    return { value: v.getUint32(4, true), data: raw.subarray(8, n - 4) }
  }

  async command(op, data, size = 0, timeout, checksum) {
    await this.send(op, data, checksum)
    return this.reply(op, size, timeout)
  }

  async identify() {
    await this.signals(false, false, 100)
    await this.signals(true, false, 100)
    await this.signals(true, true, 0)
    await this.signals(false, true, 100)
    await this.signals(false, false, 100)
    const sync = new Uint8Array(36).fill(0x55)
    sync.set([7, 7, 0x12, 0x20])
    await this.send(SYNC, sync)
    for (let i = 0; i < 8; ++i) {
      const { value } = await this.reply(SYNC, 0)
      if (value !== 0x20120707) throw new Error('Missing S3 ROM echo')
    }
    const { data } = await this.command(0x14, words(), 20)
    const info = new DataView(data.buffer, data.byteOffset, data.length)
    if (info.getUint32(12, true) !== 9) throw new Error('wrongChip')
    // Secure boot, secure download or configured flash encryption.
    if ((info.getUint32(0, true) & 5) || data[4]) throw new Error('protectedChip')
    await this.command(0x0d, words(0, 0))
    const id = await this.flashId()
    const manufacturer = id & 255
    if (!manufacturer || manufacturer === 255 || ![0x08, 0x17, 0x37].includes((id >>> 16) & 255))
      throw new Error('wrongFlash')
    await this.command(0x0b, words(0, FLASH, PREFIX, SECTOR, 256, 0xffff))
    // Test the ROM readback command before asking it to erase anything.
    await this.digest(0, SECTOR)
    return id
  }

  // SPI1 JEDEC RDID. Only temporary controller registers are touched.
  // Read back the real density before telling the ROM our flash geometry.
  async flashId() {
    const spi = 0x60002000
    const read = async offset => (await this.command(10, words(spi + offset))).value
    const set = (offset, value) => this.command(9, words(spi + offset, value, 0xffffffff, 0))
    const saved = []
    for (const offset of [0x18, 0x20, 0x28, 0x58])
      saved.push([offset, await read(offset)])
    await set(0x28, 23)
    await set(0x18, 0x90000000)
    await set(0x20, 0x7000009f)
    await set(0x58, 0)
    await set(0, 1 << 18)
    for (let i = 0; i < 12; ++i) {
      if ((await read(0)) & (1 << 18)) continue
      const id = (await read(0x58)) & 0xffffff
      for (const [offset, value] of saved) await set(offset, value)
      return id
    }
    throw new Error('Flash identification timeout')
  }

  async digest(offset, size) {
    const { data } = await this.command(0x13, words(offset, size, 0, 0), 32, 60000)
    const hex = String.fromCharCode(...data)
    if (!/^[0-9a-f]{32}$/i.test(hex)) throw new Error('Bad ROM digest')
    return hex.toLowerCase()
  }

  async write(offset, data, sent) {
    const blocks = data.length / BLOCK
    await this.command(2, words(data.length, blocks, BLOCK, offset, 0), 0, 120000)
    const payload = new Uint8Array(16 + BLOCK)
    for (let i = 0; i < blocks; ++i) {
      const block = data.subarray(i * BLOCK, (i + 1) * BLOCK)
      let xor = 0xef
      for (const byte of block) xor ^= byte
      payload.set(words(BLOCK, i, 0, 0))
      payload.set(block, 16)
      await this.command(3, payload, 0, 5000, xor)
      sent()
    }
  }

  async reset() {
    await this.signals(false, true, 200)
    await this.signals(false, false, 200)
  }

  async close() {
    try {
      if (this.reader) await bounded(this.reader.cancel(), 1000)
    } catch { /* disconnected during a read */ }
    this.reader?.releaseLock()
    this.writer?.releaseLock()
    await bounded(this.port.close(), 2000)
  }
}

const starts = (bytes, at, expected) => expected.every((byte, i) => byte < 0 || bytes[at + i] === byte)
const text = word => [...word].map(c => c.charCodeAt(0))
const skip = n => Array(n).fill(-1)

// An image for the ESP32-S3 with two segments: the loader for 8 MiB of flash,
// or one of the systems it starts, which say nothing about the flash.
const LOADER = [0xe9, 2, 2, 0x30, ...skip(8), 9, 0]
const SYSTEM = [0xe9, 2, 0, 0, ...skip(8), 9, 0]
// The mark of a system that runs from flash behind this loader. An image without it is refused.
const MAPPED = [...SYSTEM, ...skip(18), ...text('S3MAP001')]

// The parts lie where release.json says that this layout has them.
export function isLayout(image, places) {
  return Boolean(places) && image.length === FLASH && starts(image, 0, LOADER) &&
    starts(image, places.table, [0xaa, 0x50]) &&
    starts(image, places.system, MAPPED) && starts(image, places.rescue, SYSTEM)
}

// This is the only programming entry point. Copy and check the
// download before opening the user's port. MD5 only checks the transfer.
export async function installImage(port, download, release, progress, log) {
  const image = new Uint8Array(download)
  if (!isLayout(image, release.places) || !(await isPublished(image, release)))
    throw new Error('badDownload')
  const expected = md5(image)
  progress('connect')
  const rom = new Rom(port)
  await port.open({ baudRate: 115200 })
  try {
    rom.reader = port.readable.getReader()
    rom.writer = port.writable.getWriter()
    const id = await rom.identify()
    log(`ESP32-S3 · JEDEC ${id.toString(16).padStart(6, '0')} · 8 MiB`)
    let count = 0, last = 0
    progress('write', 0)
    const sent = () => {
      count += BLOCK
      const next = Math.floor(100 * count / FLASH)
      if (next !== last && next < 100) progress('write', next)
      last = next
    }
    // Leave the bootloader and partition table until the main transfer
    // has passed readback. A failed full install still requires recovery.
    const body = image.subarray(PREFIX)
    await rom.write(PREFIX, body, sent)
    if (await rom.digest(PREFIX, body.length) !== md5(body))
      throw new Error('System readback mismatch')
    await rom.write(0, image.subarray(0, PREFIX), sent)
    progress('verify', 100)
    if (await rom.digest(0, FLASH) !== expected) throw new Error('Full readback mismatch')
    log(`MD5 ${expected}`)
    try { await rom.reset() } catch (error) { log(String(error)) }
  } finally {
    try { await rom.close() } catch (error) { log(String(error)) }
  }
}
