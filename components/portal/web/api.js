// Requests to the device. Every error comes back as an ApiError with the contract's word.

export class ApiError extends Error {
  constructor(status, body) {
    super(body?.error ?? `http ${status}`)
    this.status = status
    this.word = body?.error ?? (status === 0 ? 'offline' : 'internal')
    this.body = body ?? {}
  }
}

let lost = () => {}
// Called once a request finds that the session is gone, so that the page can pair again.
export const onSessionLost = f => { lost = f }

// Paths go in the query with every byte escaped, so that + and spaces mean what they say.
export const q = path => encodeURIComponent(path)
// What a timer asks for, and every request that follows from it, carries this mark. The device
// ends the Portal over Wi-Fi after ten minutes without use, and an open page alone is no use.
export const marked = (url, timer) => timer ? `${url}${url.includes('?') ? '&' : '?'}auto=1` : url
export const fileUrl = (path, download) => `/api/file?path=${q(path)}${download ? '&download=1' : ''}`

async function check(res) {
  if (res.ok) return res
  let body = null
  try { body = await res.json() } catch {}
  const e = new ApiError(res.status, body)
  if (e.word === 'auth') lost()
  throw e
}

export async function request(method, url, { json, body, signal } = {}) {
  let res
  try {
    res = await fetch(url, {
      method, signal,
      headers: json === undefined ? {} : { 'Content-Type': 'application/json' },
      body: json === undefined ? body : JSON.stringify(json),
      credentials: 'same-origin',
      cache: 'no-store',
    })
  } catch {
    throw new ApiError(0, null)
  }
  return check(res)
}

export const get = async (url, timer) => (await request('GET', marked(url, timer))).json()
export const post = async (url, json) => (await request('POST', url, { json: json ?? {} })).json()
export const bytes = async (path, timer) => new Uint8Array(await (await request('GET', marked(fileUrl(path), timer))).arrayBuffer())
export const text = async (path, timer) => (await request('GET', marked(fileUrl(path), timer))).text()
// A device with little memory gives a long folder in pieces. `next` is where the rest starts.
export async function list(path, timer) {
  const url = `/api/files?path=${q(path)}`
  const { next, ...all } = await get(url, timer)
  for (let after = next; after;) {
    const { next, entries, ...rest } = await get(`${url}&after=${after}`, timer)
    all.entries.push(...entries)
    Object.assign(all, rest)
    after = next > after ? next : 0
  }
  return all
}

// A body sent with progress, which fetch cannot report. `sent()` is called once every byte is
// out and the answer has not come yet.
export function send(method, url, blob, { progress, sent } = {}) {
  return new Promise((done, fail) => {
    const x = new XMLHttpRequest()
    x.open(method, url)
    x.upload.onprogress = e => e.lengthComputable && progress?.(e.loaded / e.total)
    x.upload.onload = () => sent?.()
    x.onerror = () => fail(new ApiError(0, null))
    x.onload = () => {
      let body = null
      try { body = JSON.parse(x.responseText) } catch {}
      if (x.status >= 200 && x.status < 300) return done(body)
      const e = new ApiError(x.status, body)
      if (e.word === 'auth') lost()
      fail(e)
    }
    x.send(blob)
  })
}

export const put = (path, blob, since, options) =>
  send('PUT', `/api/file?path=${q(path)}${since === undefined ? '' : `&since=${since}`}`, blob, options)

// The first name of `make(n)` that is not among `taken`, compared with case ignored as the card does.
export function freeName(taken, make, start = 1) {
  const names = new Set([...taken].map(n => n.toLowerCase()))
  for (let n = start; ; n++) if (!names.has(make(n).toLowerCase())) return make(n)
}

// What a card can store in a name: characters it refuses become a dash, spaces and dots at the
// ends go, as the device's apps do it. A whole path has at most 255 bytes, and the default leaves
// room for the folder of an app, an ending, and what tells a copy from the first.
export function cleanName(s, max = 220) {
  let out = s.replace(/[\x00-\x1f\x7f\\/:*?"<>|]/g, '-').replace(/^[ .]+/, '').replace(/[ .]+$/, '')
  while (new TextEncoder().encode(out).length > max) out = [...out].slice(0, -1).join('')
  return out.replace(/[ .]+$/, '')
}
