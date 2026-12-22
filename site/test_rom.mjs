// A Web Serial port with a RAM-backed S3. Deliberately keep the parser,
// checksums and flash implementation independent of the browser module.
import assert from 'node:assert/strict'
import { createHash } from 'node:crypto'
import { test } from 'node:test'
import { installImage, isLayout } from './rom.js'

const capacity = 0x800000
const hash = (algorithm, bytes) => createHash(algorithm).update(bytes).digest('hex')
const raw = Buffer.alloc(capacity)
for (let i = 0; i < raw.length; ++i) raw[i] = (i ^ (i >>> 13)) & 255
const places = { table: 0x8000, system: 0x20000, rescue: 0x200000 }
for (const [at, flash] of [[0, [2, 0x30]], [places.system, [0, 0]], [places.rescue, [0, 0]]]) {
  raw.set([0xe9, 2, ...flash], at)
  raw.set([9, 0], at + 12)
}
raw.set(Buffer.from('S3MAP001'), places.system + 32)
raw.set([0xaa, 0x50], places.table)
const release = { size: capacity, sha256: hash('sha256', raw), places }

function packet(op, value, data, error) {
  const b = Buffer.alloc(12 + data.length)
  b.set([1, op])
  b.writeUInt16LE(data.length + 4, 2)
  b.writeUInt32LE(value, 4)
  b.set(data, 8)
  if (error) b.set([1, 5], b.length - 4)
  return Buffer.from('\xc0' + b.toString('latin1').replaceAll('\xdb', '\xdb\xdd')
    .replaceAll('\xc0', '\xdb\xdc') + '\xc0', 'latin1')
}

class Port {
  constructor(fault = '') {
    this.fault = fault
    this.signals = []
    this.flash = Buffer.alloc(capacity, 0xaa)
    this.erases = []
    this.digests = []
    this.spi = new Map([[0x18, 0xc0db0001], [0x20, 1], [0x28, 8], [0x58, 2]])
    this.original = new Map(this.spi)
    this.blocks = 0
  }

  async open(options) {
    assert.equal(options.baudRate, 115200)
    this.readable = new ReadableStream({ start: controller => { this.rx = controller } })
    this.writable = new WritableStream({ write: bytes => this.request(bytes) })
  }

  async close() {
    this.closed = true
    this.locked = this.readable.locked || this.writable.locked
  }

  async setSignals({ dataTerminalReady, requestToSend }) {
    this.signals.push(2 * Number(dataTerminalReady) + Number(requestToSend))
  }

  request(bytes) {
    assert.equal(bytes[0], 192)
    assert.equal(bytes.at(-1), 192)
    const wire = Buffer.from(bytes.subarray(1, -1)).toString('latin1')
    assert.doesNotMatch(wire, /\xc0|\xdb(?![\xdc\xdd])/)
    const b = Buffer.from(wire.replaceAll('\xdb\xdc', '\xc0').replaceAll('\xdb\xdd', '\xdb'), 'latin1')
    const op = b[1], checksum = b.readUInt32LE(4), payload = b.subarray(8)
    const word = i => payload.readUInt32LE(4 * i)
    assert.equal(b[0], 0)
    assert.equal(b.readUInt16LE(2), payload.length)
    if (op !== 3) assert.equal(checksum, 0)
    let value = 0, data = Buffer.alloc(0)
    if (op === 8) {
      assert.deepEqual(this.signals, [0, 2, 3, 1, 0])
      assert.equal(payload.toString('hex'), '07071220' + '55'.repeat(32))
      const sync = packet(8, 0x20120707, data)
      this.rx.enqueue(Buffer.from('ESP-ROM\r\n'))
      this.rx.enqueue(Buffer.concat(Array(8).fill(sync)))
      return
    } else if (op === 0x14) {
      data = Buffer.alloc(20)
      data[12] = this.fault === 'chip' ? 5 : 9
      if (this.fault === 'secure') data[0] = 1
      if (this.fault === 'encrypted') data[4] = 3
      if (this.fault === 'bad escape') return this.rx.enqueue(Buffer.from([192, 219, 0]))
      if (this.fault === 'cut') return this.rx.close()
    } else if (op === 0x0d) {
      assert.deepEqual(payload, Buffer.alloc(8))
      this.attached = true
    } else if (op === 9 || op === 10) {
      assert.ok(this.attached)
      const off = word(0) - 0x60002000
      assert.ok(!off || this.spi.has(off))
      if (op === 10) value = this.spi.get(off) ?? 0
      else if (off !== 0) this.spi.set(off, word(1))
      else {
        assert.deepEqual([word(1), word(2), word(3)], [1 << 18, 0xffffffff, 0])
        assert.deepEqual([...this.spi.values()], [0x90000000, 0x7000009f, 23, 0])
        this.spi.set(0x58, this.fault === 'small' ? 0x1640ef : 0x1740ef)
      }
    } else if (op === 11) {
      assert.deepEqual(this.spi, this.original)
      assert.deepEqual(Array.from({ length: 6 }, (_, i) => word(i)), [0, capacity, 65536, 4096, 256, 65535])
      this.configured = true
    } else if (op === 0x13) {
      assert.ok(this.configured)
      const start = word(0), length = word(1)
      assert.deepEqual([word(2), word(3)], [0, 0])
      this.digests.push([start, length])
      data = Buffer.from(hash('md5', this.flash.subarray(start, start + length)), 'ascii')
      if (this.fault === 'body' && start) data.fill(48)
      if (this.fault === 'final' && length === capacity) data.fill(48)
      if (this.fault === 'stub') data = data.subarray(0, 16)
    } else if (op === 2) {
      assert.equal(this.digests.length, this.erases.length + 1)
      this.at = word(3)
      this.index = 0
      this.count = word(1)
      assert.deepEqual([this.count * 1024, word(2), word(4)], [word(0), 1024, 0])
      this.erases.push([this.at, word(0)])
      this.flash.fill(0xff, this.at, this.at + word(0))
    } else if (op === 3) {
      assert.ok(this.index < this.count)
      assert.deepEqual([word(0), word(1), word(2), word(3)], [1024, this.index++, 0, 0])
      assert.equal(payload.length, 1040)
      const block = payload.subarray(16)
      assert.equal(checksum, block.reduce((a, b) => a ^ b, 0xef))
      this.flash.set(block, this.at)
      this.at += 1024
      this.blocks++
    } else {
      assert.fail(`unexpected command ${op}`)
    }
    const answer = packet(op, value, data, this.fault === 'reject' && op === 3)
    // Split escaped bytes in two. Use real Web Streams for cancellation.
    const split = answer.indexOf(219) + 1
    if (split) this.rx.enqueue(answer.subarray(0, split))
    this.rx.enqueue(answer.subarray(split))
  }
}

const nothing = () => {}
test('full S3 installation with progress, two readbacks and reset', async () => {
  const port = new Port(), events = [], download = Buffer.from(raw)
  await installImage(port, download, release, (stage, n) => {
    events.push([stage, n])
    if (stage === 'connect') download.fill(0)
  }, nothing)
  assert.deepEqual(port.erases, [[65536, capacity - 65536], [0, 65536]])
  assert.deepEqual(port.digests, [[0, 4096], [65536, capacity - 65536], [0, capacity]])
  assert.equal(port.blocks, 8192)
  assert.deepEqual(port.flash, raw)
  assert.deepEqual(events, [['connect', undefined],
    ...Array.from({ length: 100 }, (_, i) => ['write', i]), ['verify', 100]])
  assert.deepEqual(port.signals.slice(-2), [1, 0])
  assert.ok(port.closed && !port.locked)
})

test('bad downloads do not open the port', async () => {
  const bad = Buffer.from(raw)
  bad[100] ^= 1
  const port = new Port()
  for (const image of [bad, raw.subarray(0, 4096), Buffer.alloc(capacity)])
    await assert.rejects(installImage(port, image, release, nothing, nothing), /badDownload/)
  assert.equal(port.readable, undefined)
})

test('an image of another layout does not open the port', async () => {
  assert.ok(isLayout(raw, places))
  // The right SHA-256, but a loader and a system in another format and no rescue image.
  const old = Buffer.from(raw)
  for (const at of [0, places.system]) old.set([0xe9, 3, 2, 0x3f], at)
  old.fill(0xff, places.rescue, places.rescue + 64)
  const changed = at => {
    const image = Buffer.from(raw)
    image[at] ^= 1
    return image
  }
  const port = new Port()
  for (const image of [old, changed(places.table), changed(places.system + 32), changed(places.system + 2),
    changed(places.rescue), changed(3)]) {
    const described = { ...release, sha256: hash('sha256', image) }
    await assert.rejects(installImage(port, image, described, nothing, nothing), /badDownload/)
  }
  await assert.rejects(installImage(port, raw, { ...release, places: undefined }, nothing, nothing), /badDownload/)
  await assert.rejects(installImage(port, raw, { ...release, places: { ...places, rescue: 0x210000 } },
    nothing, nothing), /badDownload/)
  assert.equal(port.readable, undefined)
})

for (const [fault, pattern, starts = 0] of [
  ['chip', /wrongChip/], ['secure', /protectedChip/], ['encrypted', /protectedChip/],
  ['small', /wrongFlash/], ['stub', /Unexpected ROM reply/], ['bad escape', /Bad ROM escape/],
  ['cut', /disconnected/], ['reject', /rejected command/, 1], ['body', /System readback/, 1],
  ['final', /Full readback/, 2],
]) {
  test(`stops on ${fault} and releases both streams`, async () => {
    const port = new Port(fault)
    await assert.rejects(installImage(port, raw, release, nothing, nothing), pattern)
    assert.equal(port.erases.length, starts)
    if (fault === 'reject') assert.equal(port.blocks, 1)
    assert.equal(port.signals.length, 5)
    assert.ok(port.closed && !port.locked)
  })
}
