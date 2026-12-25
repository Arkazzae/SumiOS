// The same parse.c and shell.c as the device. Synchronous SDK calls run only in
// this disposable worker. Cancelling a slow card read never blocks the desktop.
const encoder = new TextEncoder(), decoder = new TextDecoder()
let api, memory
const string = at => decoder.decode(memory.subarray(at, memory.indexOf(0, at)))
function write(at, text, size = 512) {
  const bytes = encoder.encode(text)
  if (bytes.length >= size || bytes.includes(0)) throw Error('length')
  memory.set(bytes, at)
  memory[at + bytes.length] = 0
}

const OK = 0, NO_CARD = 1, MISSING = 2, FAILED = 5 // sumios/files.h
let error, folder, index, file, position, block, offset, lines
const reader = new FileReaderSync()
function get(path, blob = false) {
  const xhr = new XMLHttpRequest()
  xhr.open('GET', path, false)
  if (blob) xhr.responseType = 'blob'
  xhr.send()
  if (xhr.status === 401) throw Error('auth')
  if (xhr.status !== 200) {
    error = xhr.status === 404 ? MISSING : xhr.status === 503 ? NO_CARD : FAILED
    return null
  }
  error = OK
  return blob ? xhr.response : JSON.parse(xhr.responseText)
}
// In pieces, as list() of api.js.
function list(path) {
  const url = '/api/files?path=' + encodeURIComponent(path), all = get(url)
  for (let after = all?.next; after;) {
    const page = get(url + '&after=' + after)
    if (!page) return null
    all.entries.push(...page.entries)
    after = page.next > after ? page.next : 0
  }
  return all
}
function entry(at, item) {
  if (!item) return 0
  write(api.entry(at, item.dir, item.size), item.name, 256)
  return 1
}

const env = {
  os_error: () => error,
  os_folder_open(path) {
    folder = list(string(path))?.entries
    index = 0
    return folder ? 1 : 0
  },
  os_folder_next(handle, at) { return entry(at, folder[index++]) },
  os_folder_close() { folder = null },
  os_look(path, at) {
    const full = string(path), slash = full.lastIndexOf('/')
    const parent = list(full.slice(0, slash) || '/')
    if (!parent) return 0
    const name = full.slice(slash + 1)
    const item = parent.entries.find(e => e.name === name)
    if (!item) error = MISSING
    return entry(at, item)
  },
  os_space(free, total) {
    const root = list('/')
    if (!root) return 0
    const view = new DataView(memory.buffer)
    view.setUint32(free, Math.floor(root.free / 1024), true)
    view.setUint32(total, Math.floor(root.total / 1024), true)
    return 1
  },
  os_open(path, mode) {
    if (mode !== 0) return 0
    file = get('/api/file?path=' + encodeURIComponent(string(path)), true)
    position = 0
    return file ? 1 : 0
  },
  os_seek(handle, pos) {
    position = pos >>> 0
    return position <= file.size
  },
  os_read(handle, at, size) {
    const end = Math.min(file.size, position + size)
    if (end <= position) return 0
    // Keep only a small range in JS memory, including when tail walks backwards.
    if (!block || position < offset || end > offset + block.length) {
      offset = Math.max(0, position - 16384)
      block = new Uint8Array(reader.readAsArrayBuffer(file.slice(offset, end + 16384)))
    }
    const n = end - position
    memory.set(block.subarray(position - offset, end - offset), at)
    position = end
    return n
  },
  os_close() { file = block = null; return 1 },
  term_print(session, colour, at) {
    if (lines.length === 1000) lines.shift()
    lines.push([colour, string(at).replace(/\r$/, '')])
  },
}

async function start() {
  const { instance } = await WebAssembly.instantiateStreaming(fetch('/terminal.wasm'), { env })
  api = instance.exports
  memory = new Uint8Array(api.memory.buffer)
}

self.onmessage = async ({ data }) => {
  try {
    if (!api) await start()
    const { cwd, previous, command, history, status, complete, language, now } = data
    const d = new Date(now * 1000)
    api.clock(d.getUTCFullYear(), d.getUTCMonth() + 1, d.getUTCDate(), d.getUTCHours(), d.getUTCMinutes(), d.getUTCSeconds())
    write(api.language(), language, 8)
    write(api.cwd(), cwd)
    write(api.previous(), previous)
    write(api.input(), command)
    history.forEach((s, i) => write(api.history(i), s))
    error = OK
    lines = []
    const clear = api.run(history.length, status, complete)
    self.postMessage({ cwd: string(api.cwd()), previous: string(api.previous()), status: api.status(),
      input: string(api.input()), lines, clear })
  } catch (e) {
    self.postMessage({ error: e.message })
  }
}
