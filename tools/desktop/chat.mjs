import { complete, endpoint } from './transport.mjs'

const template = document.createElement('template')
template.innerHTML = `
<style>
:host{display:block;color-scheme:dark;--bg:#212121;--panel:#303030;--bubble:#3b3b3b;--fg:#fafafa;--muted:#bcbcbc;--edge:#484848;--warn:#ffbfa9;
 font:400 16px/1.5 system-ui,sans-serif;letter-spacing:normal;color:var(--fg);background:var(--bg);container-type:inline-size}
:host([light]){color-scheme:light;--bg:white;--panel:#f2f2f2;--bubble:#ededed;--fg:#191919;--muted:#606060;--edge:#ddd;--warn:#972900}
*{box-sizing:border-box}
[hidden]{display:none!important}
#app{height:100%;display:flex;flex-direction:column;min-width:0;flex:1;position:relative}
nav,form,.row,#notice{display:flex;align-items:center;gap:6px}
nav{padding:10px 14px;border-bottom:1px solid var(--edge)}
button,input,textarea{font:inherit;color:inherit;background:none;border:0}
button{border-radius:10px;display:flex;align-items:center;justify-content:center;gap:8px;cursor:pointer;min-height:40px;padding:0 10px;font-size:14px;font-weight:550}
button:disabled{opacity:.42;cursor:default}
button:hover:enabled{background:var(--bubble)}
button:focus-visible,input:focus-visible,form:focus-within{outline:2px solid var(--muted)}
svg{width:20px;height:20px;fill:none;stroke:currentColor;stroke-width:1.75;stroke-linecap:round;stroke-linejoin:round;flex:none}
b,.grow{flex:1;min-width:0}
b{white-space:nowrap;overflow:hidden;text-overflow:ellipsis;font-weight:600}

#log,#config{overflow:auto;overscroll-behavior:contain;flex:1;padding:20px clamp(14px,5cqw,42px)}
#log{display:flex;flex-direction:column;gap:20px;overflow-wrap:anywhere;white-space:pre-wrap}
#log>*{flex:none}
.user{align-self:flex-end;background:var(--bubble);border-radius:20px;max-width:85%;padding:9px 16px}
h1{font-size:clamp(21px,5cqw,30px);letter-spacing:-.03em;line-height:1.25;margin:0 0 16px;font-weight:650}
#welcome{margin:auto;text-align:center;white-space:normal}
#welcome button{margin:auto;color:var(--muted);text-decoration:underline;text-underline-offset:4px}
form{margin:12px clamp(12px,4cqw,30px) 20px;background:var(--panel);border:1px solid var(--edge);border-radius:24px;padding:9px 10px 9px 18px;align-items:flex-end}
textarea{flex:1;min-width:0;padding:7px 0;resize:none;outline:none;max-height:min(140px,25dvh)}
textarea::placeholder{color:var(--muted)}
.primary{background:var(--fg);color:var(--bg)}
.primary:hover:enabled{background:var(--muted)}
#send{border-radius:50%;min-height:38px;width:38px}
#notice{padding:4px 16px;color:var(--warn);font-size:14px;flex-wrap:wrap}
#notice span{flex:1;min-width:130px}
label,small{display:block;font-size:14px;margin-bottom:12px}
small,.row span{color:var(--muted)}
input{display:block;background:var(--panel);border:1px solid var(--edge);padding:10px;border-radius:10px;width:100%;margin-top:5px;font-size:16px}
.row{margin:4px 0}
.row button.grow{font-size:16px;text-align:left;min-height:46px}
.row span{font-size:13px;font-weight:400}
.row [aria-current=true]{background:var(--panel)}
#config{max-width:560px;margin:0 auto;width:100%}
#warning{color:var(--warn)}
@container(max-width:500px){nav span{display:none}nav{padding:5px 8px}form{margin-bottom:12px}}
@media(max-height:500px){nav{padding-block:0}form{margin-block:4px}#log{padding-block:8px}h1{margin-bottom:4px}}
#shell{height:100%;display:flex;position:relative}
#history{width:242px;display:flex;flex-direction:column;background:#171717;padding:10px;overflow:auto}
:host([light]) #history{background:#f8f8f8}
#history .row{justify-content:space-between;margin:0}
#history .row button{font-size:14px;min-height:40px}
#history .row b{font-weight:450}
#history svg{width:18px}
#rows{flex:1;color:var(--muted);font-size:14px;padding:4px 0}
#rows .row{color:var(--fg)}
#rows .row:hover{background:var(--panel);border-radius:10px}
#rows button:last-child{padding:0 6px}
#rows button:last-child svg{width:16px}
#prefs{justify-content:start}
h2{font-size:13px;font-weight:550;color:var(--muted);margin:24px 10px 6px}
select{font:600 16px system-ui;color:inherit;max-width:100%;border:0;background:var(--bg);text-overflow:ellipsis;cursor:pointer}
nav{border:0}
#model{flex:0 1 auto;padding:6px 4px}
#list{margin-right:4px}
#new{margin-left:auto}
#rows:empty::after{content:"Tutaj pojawią się Twoje rozmowy.";display:block;font-size:13px;margin:6px 10px}
input:read-only{color:var(--muted)}
#shell:not(.closed) #list,#shell:not(.closed) #new,#shell:not(.closed) #settings,.closed #history{display:none}
#log{padding-inline:max(20px,calc((100% - 720px)/2));line-height:1.6}
form{margin-inline:max(14px,calc((100% - 750px)/2))}
.copy{min-height:32px;width:fit-content;color:var(--muted);margin:-16px 0 0 -8px;padding:4px 8px}
.copy svg{width:17px}
@container(max-width:720px){
 #history{position:absolute;inset:0 auto 0 0;z-index:2;max-width:86%;box-shadow:0 0 0 100vw #0007;clip-path:inset(0 -100vw 0 0)}
 #shell:not(.closed) #app{visibility:hidden}
 #shell{overflow:hidden}
}
@media(min-height:600px){
 @container(min-width:721px){
  #app:has(#welcome):not(:has(#log[hidden]))::after{content:"";flex:1}
  #log:has(#welcome){padding-bottom:0}
  #welcome{margin:auto auto 0}
  #welcome h1{margin-bottom:6px}
  form{margin-inline:max(26px,calc((100% - 750px)/2))}
 }
}
</style>
<div id="shell">
<div id="history">
<div class="row"><button id="create"><svg viewBox="0 0 24 24"><path d="M12 5H5a2 2 0 0 0-2 2v12a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2v-7M15 5l4 4m-9 5-1 4 4-1 9-11-3-3Z"/></svg>Nowy czat</button>
<button id="fold" aria-label="Ukryj panel"><svg viewBox="0 0 24 24"><rect x="3" y="4" width="18" height="16" rx="3"/><path d="M9 4v16"/></svg></button></div>
<h2>Rozmowy</h2><div id="rows"></div>
<button id="prefs"><svg viewBox="0 0 24 24"><path d="M3 7h3m6 0h9M3 17h9m6 0h3"/><circle cx="9" cy="7" r="3"/><circle cx="15" cy="17" r="3"/></svg>Ustawienia czatu</button>
</div>
<div id="app">
<nav>
<button id="list" aria-label="Rozmowy" title="Rozmowy"><svg viewBox="0 0 24 24"><path d="M3 5h18M3 12h13M3 19h8"/></svg><span>Rozmowy</span></button>
<select id="model" aria-label="Dostawca i model" class="grow"></select>
<button id="new" title="Nowa rozmowa" aria-label="Nowa rozmowa"><svg viewBox="0 0 24 24"><path d="M4 12h16M12 4v16"/></svg><span>Nowa</span></button>
<button id="settings" title="Ustawienia czatu" aria-label="Ustawienia czatu"><svg viewBox="0 0 24 24"><path d="M3 7h3m6 0h9M3 17h9m6 0h3"/><circle cx="9" cy="7" r="3"/><circle cx="15" cy="17" r="3"/></svg></button>
</nav>

<div id="config" hidden>
<h1>Ustawienia czatu</h1>
<label>Adres API<input id="address" type="url" autocomplete="off" spellcheck="false" placeholder="https://api.openai.com/v1/chat/completions"></label>
<label>Model<input id="name" autocomplete="off" spellcheck="false" placeholder="Identyfikator modelu"></label>
<label>Klucz API<input id="secret" type="password" autocomplete="off" spellcheck="false" placeholder="Opcjonalny"></label>
<small>Używaj zaufanego adresu Chat Completions z obsługą CORS. Klucz pozostaje w pamięci do zamknięcia czatu lub zmiany adresu. Rozmowy zapisują się w tej przeglądarce.</small>
<div class="row"><button id="save" class="primary">Zapisz</button><button id="back">Wróć</button><div class="grow"></div><button id="theme"></button></div>
<small role="alert" id="warning"></small>
</div>
<div id="log" role="log" aria-label="Wiadomości"></div>
<div id="notice" hidden><span role="status"></span><button id="retry">Ponów</button><button id="dismiss" aria-label="Zamknij komunikat">×</button></div>
<form autocomplete="off">
<textarea rows="1" maxlength="16000" aria-label="Wiadomość" placeholder="Zapytaj o cokolwiek"></textarea>
<button id="send" class="primary"><svg viewBox="0 0 24 24"><path stroke-width="2.4" d="M12 20V4m-7 7 7-7 7 7"/></svg></button>
</form>
</div></div>`

const storage = 'sumi.chat.v1'
const errors = {
  401: 'Sprawdź klucz API.', 403: 'Brak dostępu do modelu.',
  404: 'Sprawdź adres i model.', 429: 'Przekroczono limit zapytań.',
  empty: 'Model nie zwrócił tekstu.', stream: 'Przerwano odpowiedź.',
  size: 'Odpowiedź jest zbyt długa.'
}

function mount(root, host) {
  const $ = selector => root.querySelector(selector)
  const input = $('textarea'), log = $('#log'), form = $('form')
  const address = $('#address'), secret = $('#secret'), name = $('#name')
  const nav = root.querySelectorAll('nav button, nav select')
  const profiles = {
    gpt: ['GPT', 'https://api.openai.com/v1/chat/completions', 'gpt-6-luna'],
    google: ['Google', 'https://generativelanguage.googleapis.com/v1beta/openai/chat/completions', 'gemini-3.1-flash-lite'],
    anthropic: ['Anthropic', 'https://api.anthropic.com/v1/chat/completions', 'claude-haiku-5-5'],
    ollama: ['Ollama', 'http://127.0.0.1:11434/v1/chat/completions', 'qwen3:8b'],
    custom: ['Własny (OpenAI)', '', '']
  }
  const configs = {}, shell = $('#shell'), picker = $('#model')
  let provider = 'gpt', profile, chats = [], current, job, view, theme
  let writable = true
  let saved
  try {
    saved = JSON.parse(localStorage.getItem(storage))
    if (saved) {
      if (typeof saved.provider === 'string' && Object.hasOwn(profiles, saved.provider)) provider = saved.provider
      if (typeof saved.theme === 'boolean') theme = saved.theme
      if (Array.isArray(saved.chats)) chats = saved.chats.filter(chat =>
        typeof chat?.provider === 'string' && Object.hasOwn(profiles, chat.provider) &&
        typeof chat.address === 'string' && typeof chat.model === 'string' &&
        Number.isFinite(chat.time) && Array.isArray(chat.messages) && chat.messages.length &&
        chat.messages.every(message => ['user', 'assistant'].includes(message?.role) &&
          typeof message.content === 'string'))
    }
  } catch { writable = false }
  for (const [id, [label, url, model]] of Object.entries(profiles)) {
    const item = saved?.profiles?.[id]
    let address = url
    if (['custom', 'ollama'].includes(id) && typeof item?.address === 'string' && item.address) {
      try { address = endpoint(item.address) } catch { /* use the default */ }
    }
    const modelId = typeof item?.model === 'string' && item.model.trim() ? item.model.trim() : model
    configs[id] = { address, model: modelId, key: '' }
    picker.add(new Option(label, id))
  }
  profile = configs[provider]
  function store() {
    try {
      const profiles = {}
      for (const [id, { address, model }] of Object.entries(configs)) profiles[id] = { address, model }
      localStorage.setItem(storage, JSON.stringify({ provider, profiles, chats, theme }))
      writable = true
    } catch { writable = false }
  }
  function toggle(closed) {
    shell.classList.toggle('closed', closed)
    $('#list').setAttribute('aria-expanded', String(!closed))
  }
  let compact
  const layout = new ResizeObserver(() => {
    const narrow = host.clientWidth <= 720
    if (narrow !== compact && host.clientWidth) toggle(compact = narrow)
  })
  toggle(compact = host.clientWidth <= 720)
  layout.observe(host)
  picker.onchange = () => {
    provider = picker.value
    profile = configs[provider]
    store()
    select()
    if (needsSetup()) configure()
  }
  function appearance() {
    const light = theme ?? document.body.classList.contains('light')
    host.toggleAttribute('light', light)
    $('#theme').textContent = light ? 'Tryb ciemny' : 'Tryb jasny'
  }
  const observer = new MutationObserver(appearance)
  observer.observe(document.body, { attributes: true, attributeFilter: ['class'] })
  appearance()
  $('#theme').onclick = () => {
    theme = !host.hasAttribute('light')
    appearance()
    store()
  }
  function status(message = '', retry = false) {
    if (!writable) message += ' Nie udało się zapisać historii.'
    $('#notice').hidden = !message
    $('#notice span').textContent = message
    $('#retry').hidden = !retry
  }
  function resize() {
    input.style.height = 'auto'
    input.style.height = input.scrollHeight + 'px'
    const send = $('#send')
    send.disabled = !job && !input.value.trim()
    send.title = job ? 'Zatrzymaj' : 'Wyślij'
    send.setAttribute('aria-label', send.title)
    $('#send path').setAttribute('d', job ? 'M6 6h12v12H6Z' : 'M12 20V4m-7 7 7-7 7 7')
    for (const button of nav) button.disabled = !!job
    $('#history').inert = !!job
  }
  input.oninput = resize
  function bubble(role, text, pending = false) {
    const div = document.createElement('div')
    div.className = role
    div.textContent = text
    log.append(div)
    if (role === 'assistant' && !pending) copyButton(div)
    return div
  }
  function copyButton(div) {
    const button = document.createElement('button')
    button.className = 'copy'
    button.setAttribute('aria-label', 'Kopiuj odpowiedź')
    button.innerHTML = '<svg viewBox="0 0 24 24"><rect x="8" y="8" width="13" height="13" rx="3"/><path d="M15 5V3H4a1 1 0 0 0-1 1v11h2"/></svg>'
    button.onclick = async () => {
      try {
        await navigator.clipboard.writeText(div.textContent)
        button.textContent = 'Skopiowano'
      } catch { button.textContent = 'Zaznacz i skopiuj ręcznie' }
    }
    log.append(button)
  }
  function show(next) {
    view = next
    if (compact) toggle(true)
    history()
    $('#config').hidden = next !== 'config'
    log.hidden = form.hidden = next !== 'talk'
    for (const option of picker.options) {
      const id = option.value
      option.textContent = [profiles[id][0], configs[id].model].filter(Boolean).join(' · ')
    }
    picker.value = provider
    secret.value = ''
    status()
    if (next !== 'talk') return
    log.replaceChildren()
    if (current) {
      for (const { role, content } of current.messages) bubble(role, content)
      if (!matches(current)) status('Przywróć poprzedni model i adres lub rozpocznij nową rozmowę.')
      else if (current.messages.at(-1).role === 'user') status('Brak odpowiedzi.', true)
    } else {
      log.innerHTML = '<div id="welcome"><h1>W czym mogę pomóc?</h1></div>'
      if (needsSetup()) {
        const setup = document.createElement('button')
        setup.textContent = 'Skonfiguruj połączenie'
        setup.onclick = configure
        $('#welcome').append(setup)
      }
    }
    log.scrollTop = log.scrollHeight
    resize()
    input.focus()
  }
  function needsSetup() {
    return !profile.address || !profile.model || !['ollama', 'custom'].includes(provider) && !profile.key
  }
  function select(chat) {
    current = chat
    input.value = ''
    show('talk')
  }
  $('#create').onclick = $('#new').onclick = () => select()
  $('#back').onclick = () => show('talk')
  function configure() {
    show('config')
    address.readOnly = !['custom', 'ollama'].includes(provider)
    secret.parentElement.hidden = provider === 'ollama'
    address.value = profile.address
    name.value = profile.model
    secret.placeholder = ['ollama', 'custom'].includes(provider) ? 'Opcjonalny' : 'Wymagany'
    secret.value = profile.key
    $('#warning').textContent = ''
    if (address.readOnly) secret.focus()
    else address.focus()
  }
  $('#prefs').onclick = $('#settings').onclick = () => view === 'config' ? show('talk') : configure()
  address.oninput = () => { secret.value = '' }
  $('#save').onclick = () => {
    let url
    try { url = endpoint(address.readOnly ? profiles[provider][1] : address.value) } catch {
      $('#warning').textContent = 'Podaj pełny adres HTTPS bez danych logowania, parametrów i fragmentu.'
      return
    }
    if (!name.value.trim()) {
      $('#warning').textContent = 'Podaj nazwę modelu.'
      return
    }
    const key = provider === 'ollama' ? '' : secret.value.trim()
    if ([key, ...Object.values(configs).map(item => item.key)].some(token =>
        token && (url.includes(token) || name.value.includes(token)))) {
      $('#warning').textContent = 'Usuń klucz z adresu i nazwy modelu.'
      return
    }
    if (!['ollama', 'custom'].includes(provider) && !secret.value.trim()) {
      $('#warning').textContent = 'Podaj klucz API.'
      return
    }
    if (url !== profile.address || name.value.trim() !== profile.model) {
      current = null
      if (profile.address) input.value = ''
    }
    profile = configs[provider] = { address: url, model: name.value.trim(), key }
    store()
    show('talk')
  }
  function matches(chat) {
    return chat.provider === provider && chat.address === profile.address && chat.model === profile.model
  }
  function history() {
    const rows = $('#rows')
    rows.replaceChildren()

    for (const chat of chats) {
      if (!matches(chat)) continue
      const row = document.createElement('div')
      row.className = 'row'
      row.innerHTML = '<button class="grow"><b></b></button><button aria-label="Usuń rozmowę" title="Usuń rozmowę"><svg viewBox="0 0 24 24"><path d="M3 6h18M9 6V3h6v3m-10 0 1 15h12l1-15M10 10v7m4-7v7"/></svg></button>'
      const [open, remove] = row.children
      open.setAttribute('aria-current', chat === current)
      open.firstChild.textContent = chat.messages[0].content
      open.title = new Date(chat.time).toLocaleDateString('pl', { day: 'numeric', month: 'short' })
      open.onclick = () => select(chat)
      remove.onclick = () => {
        if (!confirm('Usunąć tę rozmowę z przeglądarki?')) return
        chats = chats.filter(item => item !== chat)
        if (current === chat) current = null
        store()
        show('talk')
      }
      rows.append(row)
    }
  }
  $('#list').onclick = () => { toggle(false); $('#create').focus() }
  $('#fold').onclick = () => { toggle(true); $('#list').focus() }
  $('#dismiss').onclick = () => { $('#notice').hidden = true }
  $('#retry').onclick = () => send(true)
  async function send(retry) {
    if (job) return job.abort()
    if (needsSetup()) return configure()
    if (current && !matches(current)) return show('talk')
    if (!retry) {
      const content = input.value.trim()
      if (!content) return
      if (Object.values(configs).some(item => item.key && content.includes(item.key))) return status('Usuń klucz API z wiadomości.')
      current ??= { provider, address: profile.address, model: profile.model, messages: [] }
      current.messages.push({ role: 'user', content })
      current.time = Date.now()
      chats = [current, ...chats.filter(item => item !== current)]
      input.value = ''
      store()
    }
    job = new AbortController()
    show('talk')
    status()
    const reply = bubble('assistant', '…', true)
    log.scrollTop = log.scrollHeight
    let answer = ''
    const timer = setTimeout(() => job.abort('timeout'), 120000)
    try {
      await complete(profile, current.messages, job.signal, part => {
        const follow = log.scrollHeight - log.clientHeight - log.scrollTop < 50
        answer += part
        reply.textContent = answer
        if (follow) log.scrollTop = log.scrollHeight
      })
      if (profile.key) answer = answer.replaceAll(profile.key, '[ukryto]')
      reply.textContent = answer
      copyButton(reply)
      current.messages.push({ role: 'assistant', content: answer })
      store()
      status()
    } catch (error) {
      reply.remove()
      const reason = job.signal.reason
      status(reason === 'timeout' ? 'Upłynął czas oczekiwania.' : reason ? 'Zatrzymano.' :
        errors[error.message] || 'Sprawdź połączenie, adres i obsługę CORS.', true)
    } finally {
      clearTimeout(timer)
      job = null
      resize()
    }
  }
  form.onsubmit = event => { event.preventDefault(); send(false) }
  const events = new AbortController()
  root.addEventListener('keydown', event => {
    if (event.isComposing) return
    if (event.key === 'Enter' && !event.shiftKey && event.target === input) {
      event.preventDefault()
      if (!job) send(false)
    }
    if (event.key === 'Enter' && view === 'config' && event.target.matches('input')) {
      event.preventDefault()
      $('#save').click()
    }
    if (event.key === 'Escape' && !shell.classList.contains('closed') && compact) {
      event.stopPropagation()
      toggle(true)
      host.resume()
      return
    }
    if (event.key === 'Escape' && (job || view !== 'talk')) {
      event.stopPropagation()
      if (job) job.abort()
      else show('talk')
    }
  }, { signal: events.signal })
  select()
  host.resume = () => (view === 'talk' ? input : view === 'config' ? address : $('#list')).focus()
  return () => {
    events.abort()
    layout.disconnect()
    observer.disconnect()
    job?.abort()
    for (const item of Object.values(configs)) item.key = ''
    secret.value = ''
  }
}

customElements.define('sumi-chat', class extends HTMLElement {
  connectedCallback() {
    const root = this.shadowRoot || this.attachShadow({ mode: 'open' })
    if (!window.isSecureContext) {
      root.textContent = 'Otwórz czat przez HTTPS lub na localhost.'
      return
    }
    root.replaceChildren(template.content.cloneNode(true))
    this.dispose = mount(root, this)
  }
  disconnectedCallback() { this.dispose?.() }
})
