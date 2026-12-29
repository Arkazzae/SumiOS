// The accounts of the built-in services in the mock, with the rules of components/system/src/direct,
// and sample answers for the calls that would go to a server. All of it lives in memory.
import { createHash, randomBytes } from 'node:crypto'
import { existsSync, mkdirSync, statSync, writeFileSync } from 'node:fs'
import { basename, join } from 'node:path'

const DENIED = -4, UNCONFIGURED = -2, TOO_LARGE = -6, CHANGED = -8
const PROFILES = 8, CONFIG = 4096, PEM_MAX = 3071
const KEYS = ['name', 'host', 'user', 'password', 'from', 'smtp', 'send', 'url', 'token', 'repo', 'actions', 'port',
  'control', 'root', 'upload', 'implicit', 'pin', 'key']
const SAME = ['host', 'smtp', 'user', 'url', 'port', 'repo', 'pin', 'from']
const bytes = s => Buffer.byteLength(s)

export class ServiceError extends Error {
  constructor(code) {
    super('service ' + code)
    this.code = code
  }
}
const stop = code => { throw new ServiceError(code) }

const hostOk = s => /^[\w.-]{1,120}$/.test(s)
const portOk = s => /^\d{1,5}$/.test(s) && +s >= 1 && +s <= 65535
function urlOk(s) {
  const m = /^https:\/\/([^/:?#]+)(?::([^/?#]*))?(?:[/?].*)?$/.exec(s)
  return !!m && hostOk(m[1]) && (m[2] === undefined || portOk(m[2]))
}

// As direct_fault, but only whether the service can use the profile.
function usable(id, p) {
  const v = key => p[key] ?? ''
  if (!v('name') || bytes(v('name')) > 48 || bytes(v('user')) > 120 || bytes(v('password')) > 256) return false
  if (v('port') && !portOk(v('port'))) return false
  if (id === 'github') return v('token').length <= 256 && /^[\w.-]+\/[\w.-]+$/.test(v('repo')) &&
    !v('repo').split('/').some(part => part === '.' || part === '..')
  if (id === 'news') return urlOk(v('url'))
  if (id === 'nami' ? !urlOk(v('url')) || v('url').includes('?') : !hostOk(v('host'))) return false
  if (id === 'docker') return true
  if (id === 'ssh' && v('key') && !/^([1-9]|1[0-6]) [\w+/]{43}$/.test(v('key'))) return false
  if (!v('user') || !(v('password') || id === 'ssh' && v('key'))) return false
  if (id === 'ssh') return /^SHA256:.{43}$/.test(v('pin'))
  if (id === 'mail') return v('send') !== '1' || hostOk(v('smtp'))
  return bytes(v('root')) <= 150
}

function parse(id, text) {
  const out = []
  for (const line of text.split('\n')) {
    if (!line || line[0] === '#') continue
    if (/[\x00-\x1f\x7f]/.test(line)) stop(DENIED)
    if (line === '[profile]') {
      if (out.length === (id === 'mail' ? 1 : PROFILES)) stop(DENIED)
      out.push({})
      continue
    }
    const at = line.indexOf('='), key = line.slice(0, at), p = out.at(-1)
    if (!p || at < 1 || Object.hasOwn(p, key) || ![...KEYS, 'keep'].includes(key)) stop(DENIED)
    p[key] = line.slice(at + 1)
  }
  return out
}

function pemOk(kind, text) {
  const has = what => new RegExp(`-----BEGIN (${what})-----[^]+?-----END \\1-----`).test(text)
  return kind !== 'key' ? has('CERTIFICATE')
    : has('(?:RSA |EC )?PRIVATE KEY') && !/-----BEGIN ENCRYPTED|Proc-Type:.*ENCRYPTED/.test(text)
}

// Accounts to start with, so that the list shows one of each kind.
export const EXAMPLES = {
  docker: { profiles: [{ name: 'Domowy serwer', host: 'nas.example.com', port: '2376', control: '1' }], keys: [{ ca: true, crt: true, key: false }] },
  mail: { profiles: [{ name: 'ola@example.com', user: 'ola@example.com', password: 'example', host: 'imap.example.com',
    smtp: 'smtp.example.com', send: '1', from: '' }] },
  news: { profiles: [{ name: 'Rower w mieście', url: 'https://rower.example.com/feed.xml' },
    { name: 'Kuchnia Oli', url: 'https://kuchnia.example.com/feed.xml' }] },
}

const table = rows => rows.map(row => row.join('\t') + '\n').join('')

// What the servers would say. Each service gets its profile, the rest of the call and the card.
function samples(card, now) {
  const mails = [['Ola Mazur', 'Okładki w Nami', '10:42', 'u', 'mazur@example.com', '1:5'],
    ['Michał Nowak', 'Jutro w pracowni', '9:18', '*', 'michal@example.com', '1:4'],
    ['Studio Północ', 'Zdjęcia z otwarcia', 'wczoraj', '', 'studio@example.com', '1:3'],
    ['Natalia Brzeg', 'Rezerwacja sali na czwartek', 'wtorek', 'u', 'natalia@example.com', '1:2']]
  const containers = [['a'.repeat(64), 'navidrome', 'running', 'deluan/navidrome:latest'],
    ['b'.repeat(64), 'assistant', 'running', 'home-assistant:stable'], ['c'.repeat(64), 'backup', 'exited', 'alpine:latest']]
  const albums = [['a', 'Mierzeja', 'Pola K.', '2026'], ['b', 'W stronę wody', 'Na skraju', '2025'],
    ['c', 'Nocny pociąg', 'Studio Północ', '2024'], ['d', 'Półwysep', 'Pola K.', '2023']]
  const songs = [['Sztorm', 226], ['Nurt', 275], ['Daleko', 217], ['Latarnia', 216]]
  const folders = { '': [['Praca', 'dir', 0], ['notatki.txt', 'file', 28], ['zdjecie.bmp', 'file', 42770]],
    Praca: [['plan.txt', 'file', 512]] }
  const player = { mode: 0, song: 0, at: 0, since: 0 }
  const played = () => player.mode === 2 ? player.at + (now() - player.since) / 1000 : player.at
  const play = song => Object.assign(player, { mode: 2, song: (song + songs.length) % songs.length, at: 0, since: now() })
  const container = key => containers.find(row => row[0] === key) ?? stop(DENIED)
  const split = path => [path.split('/').slice(0, -1).join('/'), path.split('/').at(-1)]

  return {
    mail: {
      list: () => table(mails),
      read: (_, id) => `Cześć,\n\n${mails.find(row => row[5] === id)?.[1] ?? stop(DENIED)}: szczegóły wyślę wieczorem.\n\nDo usłyszenia`,
      star(_, rest) {
        const [id, on] = rest.split('\t'), row = mails.find(row => row[5] === id) ?? stop(DENIED)
        row[3] = row[3].replace('*', '') + (on === '1' ? '*' : '')
        return ''
      },
      send: p => p.send === '1' ? '' : stop(DENIED),
    },
    news: {
      list: (_, rest, all) => table(all.flatMap(({ name }) => [
        [name, 'Nowy most dla pieszych otwarty już w sobotę', '9:40', 'Most łączy dwie części parku. Otwarcie w sobotę o 11.00.'],
        [name, 'Dziś wiatr z północy', '7:30', 'Dzisiaj warto zabrać kurtkę.']])),
    },
    github: {
      list: ({ repo }) => table([[repo, 'i', 'Okładki w Nami', '#42', '42', '@ola', '10:42'],
        [repo, 'p', 'Widok albumu', '#43', '43', '@michal', '9:36'], [repo, 'x', 'Tests', 'main', '122', '@ola', '8:30']]),
      read: () => 'Większa okładka w widoku utworu. Zachowana proporcja 1:1.',
      diff: () => 'nami/app.c\t+1\t−1\n@@ -24,3 +24,3 @@\n  int x = 12;\n- int cover = 76;\n+ int cover = 96;\n  draw_art(x, cover);',
    },
    docker: {
      list: () => table(containers),
      logs: (_, key) => container(key) && '10:32:18  INFO  Starting\n10:32:18  INFO  Library scan complete\n10:32:19  INFO  Listening on port 4533',
      ...Object.fromEntries([['start', 'running'], ['stop', 'exited'], ['restart', 'running']].map(([action, state]) =>
        [action, (p, key) => {
          if (p.control !== '1') stop(DENIED)
          container(key)[2] = state
          return ''
        }])),
    },
    ftp: {
      list: (_, path) => table(folders[path] ?? stop(DENIED)),
      // The file lands in /ftp on the card, as on the device.
      get(_, rest) {
        const [path, size] = rest.split('\n'), name = basename(path), to = join(card, 'ftp', name)
        if (existsSync(to)) stop(CHANGED)
        mkdirSync(join(card, 'ftp'), { recursive: true })
        writeFileSync(to, 'x'.repeat(+size))
        return ''
      },
      put(p, rest) {
        const [folder, name] = split(rest.split('\n')[0]), list = folders[folder]
        if (p.upload !== '1' || !list) stop(DENIED)
        if (list.some(row => row[0] === name)) stop(CHANGED)
        list.push([name, 'file', statSync(join(card, 'ftp', basename(name))).size])
        return ''
      },
    },
    ssh: {
      exec(p, line) {
        const said = { whoami: p.user, hostname: p.host, pwd: '/home/' + p.user, ls: 'backup  music  notes.txt',
          uptime: '10:32  up 12 days,  3:04,  1 user,  load average: 0.08, 0.03, 0.01', 'uname -a': `Linux ${p.host} 6.12.0 aarch64 GNU/Linux` }
        if (line.startsWith('echo ')) return line.slice(5)
        return Object.hasOwn(said, line) ? said[line] : `sh: ${line.split(' ')[0]}: not found`
      },
    },
    nami: {
      albums: (_, page) => +page ? '' : table(albums),
      tracks: (_, rest) => +rest.split('\t')[1] ? '' : table(songs.map(([name, seconds], i) => [name, seconds, 't' + i])),
      cover: () => '', // The window draws its own.
      state() {
        if (player.mode === 2 && played() >= songs[player.song][1]) play(player.song + 1)
        return [player.mode, 1, Math.floor(played()), songs[player.song][1], player.mode ? songs[player.song][0] : ''].join('\t')
      },
      play: (_, rest) => play(+rest.split('\t')[2]) && '',
      pause: () => Object.assign(player, { at: played(), mode: 3 }) && '',
      resume: () => Object.assign(player, { since: now(), mode: 2 }) && '',
      stop: () => Object.assign(player, { mode: 0, at: 0 }) && '',
      next: () => play(player.song + 1) && '', prev: () => play(player.song - 1) && '',
    },
  }
}

// `accounts` is what is there at first, as EXAMPLES. `answers` come before the samples.
export function makeAccounts({ ids, accounts = {}, answers = {}, card, now }) {
  const kept = new Map(ids.map(id => [id, structuredClone(accounts[id]?.profiles ?? [])]))
  const noKeys = () => ({ ca: false, crt: false, key: false })
  const files = Array.from({ length: PROFILES }, (_, i) => ({ ...noKeys(), ...accounts.docker?.keys?.[i] }))
  const said = samples(card, now)
  const logins = new Map() // SSH's keys by their places on the card, only the public halves.

  // As key_moved and ssh_named: a key goes only where the address or the pin is the old one,
  // and a new key has to be there.
  function keyed(next, old) {
    const at = p => p.host + ':' + (p.port || '22'), place = p => p.key?.split(' ')[0]
    for (const [i, p] of next.entries()) {
      if (!p.key) continue
      const was = old.find(o => o.key && place(o) === place(p))
      if (next.slice(0, i).some(o => o.key && place(o) === place(p)) ||
        (was ? was.key !== p.key || at(was) !== at(p) && was.pin !== p.pin : logins.get(+place(p)) !== p.key.split(' ')[1])) stop(CHANGED)
    }
  }
  function tidy() {
    const named = kept.get('ssh').map(p => +(p.key ?? '').split(' ')[0])
    for (const n of logins.keys()) if (!named.includes(n)) logins.delete(n)
    return ''
  }

  function save(id, text) {
    if (bytes(text) >= CONFIG) stop(TOO_LARGE)
    const old = kept.get(id), next = parse(id, text), secret = id === 'github' ? 'token' : 'password'
    if (!next.length && text) stop(DENIED)
    for (const p of next) {
      if (p.keep) {
        const was = /^[0-7]$/.test(p.keep) && old[p.keep]
        // A kept secret goes only to where it was meant for.
        if (!was || SAME.some(key => (p[key] ?? '') !== (was[key] ?? '')) || (p.implicit === '1') !== (was.implicit === '1')) stop(CHANGED)
        if (p[secret] === '') p[secret] = was[secret] ?? ''
      }
      delete p.keep
      if (!usable(id, p)) stop(DENIED)
    }
    if (id === 'ssh') keyed(next, old)
    kept.set(id, next)
    if (id === 'ssh') tidy()
    return ''
  }

  const settings = id => kept.get(id).map(p => '[profile]\n' + (p.password || p.token ? 'stored=1\n' : '') +
    Object.entries(p).filter(([key]) => key !== 'password' && key !== 'token').map(([key, value]) => `${key}=${value}\n`).join('')).join('')

  const ssh = {
    tidy,
    // Makes up a key. A file gives the same one each time, by the type that its bytes name.
    key(rest) {
      if (rest !== 'new') {
        const body = /-----BEGIN OPENSSH PRIVATE KEY-----([^]+)-----END/.exec(rest)?.[1]
        const seen = body ? Buffer.from(body, 'base64').toString('latin1') : ''
        const why = /BEGIN RSA|ssh-rsa/.test(rest + seen) ? 'rsa' : /BEGIN EC |ecdsa-/.test(rest + seen) ? 'ecdsa'
          : /ENCRYPTED|bcrypt/.test(rest + seen) ? 'locked' : !seen ? 'none' : seen.includes('ssh-ed25519') ? '' : 'other'
        if (why) return `refused=${why}\n`
      }
      let n = 1
      while (logins.has(n)) n++
      const half = rest === 'new' ? randomBytes(32) : createHash('sha256').update(rest).digest()
      // The first of the 43 letters has two bits of the type, which are clear.
      const tail = Buffer.concat([Buffer.alloc(1), half]).toString('base64').slice(1)
      logins.set(n, tail)
      return `key=${n} ${tail}\n`
    },
  }

  const docker = {
    keys: () => JSON.stringify({ keys: files }),
    key(rest) {
      const m = /^([1-8]) (ca|crt|key)\n([^]*)$/.exec(rest)
      if (!m) stop(DENIED)
      if (bytes(m[3]) > PEM_MAX) stop(TOO_LARGE)
      if (m[3] && !pemOk(m[2], m[3])) stop(DENIED)
      files[m[1] - 1][m[2]] = !!m[3]
      return ''
    },
    drop(rest) {
      if (!/^[1-8]$/.test(rest) || !kept.get('docker')[rest - 1]) stop(DENIED)
      kept.get('docker').splice(rest - 1, 1)
      files.splice(rest - 1, 1)
      files.push(noKeys())
      return ''
    },
  }

  function hosts(id) {
    const second = { github: p => p.repo, nami: () => 'Subsonic', ftp: () => 'FTPS' }[id] ?? (p => p.host)
    return table(kept.get(id).map(p => [p.name, second(p)]))
  }

  return {
    // The answer to a call as text. Throws a ServiceError with the device's code.
    call(text) {
      const [id, action] = text.split('\n', 2), rest = text.slice(id.length + (action ?? '').length + 2)
      const own = Object.hasOwn(answers, id) ? answers[id] : {}
      if (Object.hasOwn(own, action)) return own[action]
      if (!kept.has(id)) stop(DENIED)
      if (action === 'settings') return settings(id)
      if (action === 'save') return save(id, rest)
      if (id === 'docker' && Object.hasOwn(docker, action)) return docker[action](rest)
      if (id === 'ssh' && Object.hasOwn(ssh, action)) return ssh[action](rest)
      const all = kept.get(id)
      if (!all.length) stop(UNCONFIGURED)
      if (action === 'hosts' || action === 'servers') return hosts(id)
      if (!Object.hasOwn(said[id], action)) stop(DENIED)
      if (id === 'mail' || id === 'news') return said[id][action](all[0], rest, all)
      const at = /^(\d+)(?:[\t\n]([^]*))?$/.exec(rest), p = at && all[id === 'github' ? at[1] % all.length : at[1]]
      return p ? said[id][action](p, at[2] ?? '') : stop(DENIED)
    },
    // What /api/apps?accounts=1 says about one service.
    about(id) {
      const all = kept.get(id)
      let label = all[0]?.name ?? ''
      while (bytes(label) > 48) label = [...label].slice(0, -1).join('')
      return { account: 'service', profiles: all.length, ...label && { label } }
    },
  }
}
