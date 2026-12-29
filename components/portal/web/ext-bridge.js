// The Portal's side of an app window. The window runs in a sandboxed frame with no origin of its
// own, so it has no cookie and no fetch to the device. Every call it makes arrives here as a
// message and is checked against what its app declared in portal.json: its own service's calls,
// its own account form, whether it holds unsaved text and, for a window the device grants a
// folder, a question about files. Nothing else. No DOM here, so the checks run in Node too.

// Bytes of the argument of a call, as UTF-8. The device takes a service request of up to 6143
// bytes: the id, the call and this, with a newline after each of the first two.
export const ARG_MAX = 6000
export const MESSAGE_MAX = 2 * ARG_MAX + 256 // Characters of the whole message, as JSON.
// Bytes of an answer to a call the app declared as binary. A Nami cover has 18432.
export const BINARY_MAX = 32 * 1024
// Calls only the Portal makes: the account form's, the ticket's and those that move files.
export const CORE_ONLY = new Set(['settings', 'save', 'poll', 'cancel', 'get', 'put'])
// The one folder on the card an app's window may ask about, by app id. The device says whether
// this window gets it, see grant() below.
const FOLDERS = { ftp: '/ftp' }
export const FILE_MAX = 16 * 1024 * 1024 // Bytes of a file the device moves.
export const PICK_MAX = 16 // Files of one upload.
// Ids of the Portal's own windows and service clients, and the words /api/service takes in the
// place of an id. An app's window never has one of them.
const RESERVED = new Set(['screen', 'files', 'notes', 'paint', 'store', 'settings', 'terminal', 'launcher',
  'calendar', 'flashcards', 'reader',
  'radio', 'music', 'recorder', 'sushi', 'poll', 'cancel'])
export const extensionIdOk = id => typeof id === 'string' && /^[a-z0-9-]{1,15}$/.test(id) && !RESERVED.has(id)
const OPS = { ready: ['sumi', 'call', 'op'], account: ['sumi', 'call', 'op'], unsaved: ['sumi', 'call', 'op', 'value'],
  service: ['sumi', 'call', 'op', 'action', 'arg'], send: ['sumi', 'call', 'op', 'profile', 'folder'],
  receive: ['sumi', 'call', 'op', 'profile', 'folder', 'name', 'size'] }
const bytes = s => new TextEncoder().encode(s).length

// A file name as the device takes it, with nothing in it that shows as something else, such as a
// mark that turns the direction of the text.
export const fileNameOk = s => typeof s === 'string' && bytes(s) >= 1 && bytes(s) <= 128 &&
  !/^\.|[. ]$|[\\/:*?"<>|]|[\p{Cc}\p{Cf}\p{Cs}\p{Zl}\p{Zp}]/u.test(s)
const between = (n, max) => Number.isInteger(n) && n >= 0 && n <= max

// The declaration with its folder only when the device granted it to this window.
export function grant(declared, folders) {
  const { folder, ...rest } = declared
  return folder !== undefined && folders && Object.hasOwn(folders, declared.id) && folders[declared.id] === folder
    ? declared : rest
}

// What a message asks, or why it is refused. A message that is not from the frame is not
// answered at all: { ignore }. One that is gets { refuse, call } and an answer that says so.
export function check(declared, frame, event) {
  if (!frame || event.source !== frame) return { ignore: 'source' }
  // A sandboxed frame without allow-same-origin always says "null".
  if (event.origin !== 'null') return { ignore: 'origin' }
  const m = event.data
  if (!m || typeof m !== 'object' || Array.isArray(m) || Object.getPrototypeOf(m) !== Object.prototype ||
      m.sumi !== 1) return { ignore: 'shape' }
  const call = Number.isInteger(m.call) && m.call > 0 && m.call < 2 ** 31 ? m.call : 0
  if (!call) return { ignore: 'shape' }
  let size
  try { size = JSON.stringify(m).length } catch { return { refuse: 'denied', call } }
  if (size > MESSAGE_MAX) return { refuse: 'too-large', call }
  const keys = OPS[m.op]
  if (!keys || Object.keys(m).some(k => !keys.includes(k))) return { refuse: 'denied', call }
  if (m.op === 'account') return declared.account === undefined ? { refuse: 'denied', call } : { call, op: 'account' }
  if (m.op === 'ready') return { call, op: 'ready' }
  if (m.op === 'unsaved') return typeof m.value === 'boolean' ? { call, op: 'unsaved', value: m.value } : { refuse: 'denied', call }
  if (m.op === 'send' || m.op === 'receive') {
    const { profile, folder, name, size } = m, one = m.op === 'receive'
    if (!declared.folder || !between(profile, 7) || typeof folder !== 'string' ||
        (folder && !folder.split('/').every(fileNameOk)) || (one && (!fileNameOk(name) || !between(size, FILE_MAX))))
      return { refuse: 'denied', call }
    if (bytes(folder) + (one ? bytes(name) : 128) > 389) return { refuse: 'too-large', call }
    return { call, op: m.op, profile, folder, ...one && { name, size } }
  }
  const { action, arg } = m
  if (typeof action !== 'string' || typeof arg !== 'string' || CORE_ONLY.has(action) ||
      !Array.isArray(declared.service) || !declared.service.includes(action)) return { refuse: 'denied', call }
  if (bytes(arg) > ARG_MAX) return { refuse: 'too-large', call }
  return { call, op: 'service', action, arg }
}

// The words a failed service call is answered with. The device's code goes along.
function failure(e) {
  if (['blocked', 'denied'].includes(e?.word)) return { error: e.word }
  if (e?.message === 'closed' || e?.message === 'cancel') return { error: 'closed' }
  const code = e?.body?.code
  return Number.isInteger(code) ? { error: 'failed', code } : { error: 'failed' }
}

// Answers one frame. `send(action, arg, binary)` makes the call to the app's own service, with the app's
// id put in by the caller; `account()` shows the Portal's account form; `unsaved(on)` notes that
// closing the window would lose something; `transfer(asked)` puts a question about files to the
// person and gives done or cancelled. One service call or question at a time.
export function makeBridge({ id, declared, frame, send, account, unsaved, transfer, hello }) {
  let pending = 0, asking = false, live = true
  const answer = (call, fields, transfer) => {
    // The frame's origin is opaque, so no other target can be named. Only its window gets it.
    if (live) frame()?.postMessage({ sumi: 1, reply: call, ...fields }, '*', transfer)
  }
  async function handle(event) {
    if (!live) return null
    const asked = check(declared, frame(), event)
    if (asked.ignore) return asked
    const { call } = asked
    if (asked.refuse) {
      answer(call, { error: asked.refuse })
      return asked
    }
    if (asked.op === 'ready') {
      answer(call, { value: { id, version: declared.version, ...hello() } })
      return asked
    }
    if (asked.op === 'account' && !asking) {
      answer(call, { value: true })
      account()
      return asked
    }
    if (asked.op === 'unsaved') {
      unsaved(asked.value)
      answer(call, { value: true })
      return asked
    }
    if (pending || asked.op === 'account') {
      answer(call, { error: 'busy' })
      return { refuse: 'busy', call }
    }
    pending = call
    asking = asked.op !== 'service'
    try {
      if (asking) {
        answer(call, { value: await transfer(asked) })
        return asked
      }
      // Which calls answer in bytes is the app's declaration to make, never the message's.
      const binary = !!declared.binary?.includes(asked.action)
      const value = await send(asked.action, asked.arg, binary)
      if (!binary) answer(call, { value: String(value) })
      else if (!(value instanceof Uint8Array)) answer(call, { error: 'failed' })
      else if (value.byteLength > BINARY_MAX) answer(call, { error: 'too-large' })
      else {
        // A copy of the bytes alone, whatever buffer they lie in, given away to the frame.
        const bytes = value.slice()
        answer(call, { value: bytes }, [bytes.buffer])
      }
    } catch (e) {
      answer(call, failure(e))
    } finally {
      pending = 0
      asking = false
    }
    return asked
  }
  return { handle, dispose() { live = false } }
}

const plain = v => !!v && typeof v === 'object' && !Array.isArray(v)
const texts = (v, test) => plain(v) && Object.entries(v).every(([k, s]) => typeof s === 'string' && test(k, s))

// The account fields of a declaration, as tools/apps/portal.py allows them, or null.
export function accountFields(spec) {
  if (typeof spec !== 'string') return null
  const fields = []
  for (const part of spec.split(' ')) {
    const m = /^([a-z]{1,15})([?!*]{0,2})$/.exec(part)
    if (!m || new Set(m[2]).size !== m[2].length || (m[2].includes('!') && m[2].length > 1)) return null
    fields.push(m[1])
  }
  if (fields.length > 8 || new Set(fields).size !== fields.length ||
      fields.some(f => ['name', 'keep', 'stored'].includes(f))) return null
  return fields
}

// A portal.json as the device served it, checked as tools/apps/portal.py checks the key it is
// made from, or null. A file on the card may have been made by hand. The id has to be the one asked for.
export function readDeclaration(id, value) {
  if (!plain(value) || value.id !== id || !extensionIdOk(id)) return null
  const { version, name, names = {}, service, binary = [], window: size, account, help = {}, examples = {}, folder } = value
  const fields = account === undefined ? [] : accountFields(account)
  const ok = (folder === undefined || (Object.hasOwn(FOLDERS, id) && folder === FOLDERS[id])) &&
    typeof version === 'string' && version.length >= 1 && version.length <= 15 &&
    typeof name === 'string' && name.length >= 1 && name.length <= 31 &&
    texts(names, (k, s) => /^[a-z]{2}$/.test(k) && s.length <= 31) &&
    Array.isArray(service) && service.length <= 16 && new Set(service).size === service.length &&
    service.every(a => typeof a === 'string' && /^[a-z]{1,15}$/.test(a) && !CORE_ONLY.has(a)) &&
    Array.isArray(binary) && new Set(binary).size === binary.length && binary.every(a => service.includes(a)) &&
    Array.isArray(size) && size.length === 2 && size.every(Number.isInteger) &&
    size[0] >= 320 && size[0] <= 1600 && size[1] >= 240 && size[1] <= 1200 &&
    fields !== null && texts(help, (k, s) => /^[a-z]{2}$/.test(k) && new TextEncoder().encode(s).length <= 240) &&
    texts(examples, (k, s) => fields.includes(k) && new TextEncoder().encode(s).length <= 64) &&
    (account !== undefined || (!Object.keys(help).length && !Object.keys(examples).length))
  return ok ? value : null
}
