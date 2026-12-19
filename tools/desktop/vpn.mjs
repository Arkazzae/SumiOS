const states = {
  connected: 'Połączono', disconnected: 'Rozłączono', connecting: 'Łączenie…',
  disconnecting: 'Rozłączanie…', login: 'Zaloguj się w Tailscale',
  unavailable: 'Profil niedostępny', unknown: 'Stan nieznany'
}
const actions = { connect: 'Połącz', disconnect: 'Rozłącz', open: 'Otwórz Tailscale' }
const local = ['127.0.0.1', 'localhost', '[::1]'].includes(location.hostname) &&
  ['http:', 'https:'].includes(location.protocol)

customElements.define('sumi-vpn', class extends HTMLElement {
  constructor() {
    super()
    const root = this.attachShadow({ mode: 'open' })
    root.innerHTML = `
<style>
:host{display:block;height:100%;overflow:auto;container-type:inline-size;color:#202336;background:#fff;
 font:450 14px/1.45 system-ui,sans-serif;--muted:#60647a;--edge:#e5e6ef;--blue:#3546bd}
*{box-sizing:border-box}
[hidden]{display:none!important}
article{max-width:570px;margin:auto;padding:16px clamp(15px,6cqw,34px) 25px;overflow-wrap:anywhere}
header,section,label{display:flex;align-items:center;justify-content:space-between;gap:12px}
header{color:var(--muted);font-size:13px}
button,select{font:inherit;color:inherit;min-height:39px;border:0;border-radius:10px;padding:8px 13px;background:#eff0fa;cursor:pointer;font-weight:600}
button{color:var(--blue)}
button:hover{filter:brightness(.95)}
button:disabled,select:disabled{opacity:.6;cursor:default}
.primary{color:white;background:var(--blue)}
figure{margin:18px auto 25px;text-align:center;--tone:#576078}
figure[data-state=connected]{--tone:#08785d}
figure[data-state=connecting],figure[data-state=disconnecting]{--tone:var(--blue)}
#mark{width:93px;margin:0 auto 15px;color:var(--tone);padding:19px;border-radius:50%;
 background:color-mix(in srgb,currentColor 10%,white);box-shadow:0 0 0 7px color-mix(in srgb,currentColor 4%,white)}
svg{display:block;width:100%}
h2{font-size:clamp(22px,6cqw,28px);line-height:1.15;letter-spacing:-.035em;margin:0 0 6px}
p{margin:4px 0;color:var(--muted)}
section,details{padding:14px 0;border-top:1px solid var(--edge)}
section button{flex:none}
select{max-width:62%;text-overflow:ellipsis}
#buttons{display:flex;gap:8px;justify-content:center;flex-wrap:wrap}
#buttons:not(:empty){margin-top:16px}
summary{cursor:pointer;font-weight:600}
details p,label{margin-top:10px}
input{width:18px;height:18px;accent-color:var(--blue)}
output{display:block;color:var(--blue);font-weight:550;margin-bottom:12px}
output:empty{display:none}
@container(max-width:370px){#probe{display:block}#probe button{margin-top:8px}}
</style>
<article>
<header><span>Mac <span id="time"></span></span><button id="refresh">↻ Odśwież</button></header>
<figure>
<div id="mark" aria-hidden="true"><!--mark--></div>
<div role="status"><h2></h2><p id="subtitle"></p></div>
<div id="buttons"></div>
</figure>
<section id="profile" hidden><label for="profiles">Profil VPN</label><select id="profiles"></select></section>
<section id="probe" hidden><div><b>Serwer czatu</b><p>Test TLS sprawdza dostęp i certyfikat serwera. Nie potwierdza trasy przez VPN.</p></div><button id="test">Sprawdź</button></section>
<output></output>
<details id="privacy"><summary>Prywatność</summary>
<label>Ukryj nazwy profili Maca<input type="checkbox" checked></label>
<p>Serwer nie przekazuje adresów IP urządzenia. Nazwy profili pozostają w pamięci okna. Test TLS nie wysyła klucza ani treści czatu.</p></details>
</article>`
    this.get = selector => root.querySelector(selector)
    this.get('#profiles').onchange = () => this.render()
    this.get('input').onchange = () => this.render()
    this.get('#refresh').onclick = () => this.resume()
    this.get('#test').onclick = () => this.request('probe')
  }

  connectedCallback() { this.resume() }
  disconnectedCallback() { this.pending?.abort(); clearTimeout(this.timer) }
  resume() { return this.request('status') }

  render(message = '') {
    const $ = this.get
    const profiles = this.status?.profiles || []
    const select = $('#profiles')
    const previous = select.value
    select.replaceChildren(...profiles.map((p, index) => {
      const name = p.id === 'tailscale' ? 'Tailscale' : $('input').checked ? 'Profil ' + index : p.name
      return new Option(name, p.id)
    }))
    if (profiles.some(p => p.id === previous)) select.value = previous
    else if (profiles.some(p => p.state === 'connected')) select.value = profiles.find(p => p.state === 'connected').id
    const profile = profiles[select.selectedIndex]
    const busy = Boolean(this.pending)
    $('#time').textContent = this.time ? '· Odczyt ' + this.time : ''
    $('#refresh').hidden = !local
    $('#profile').hidden = profiles.length < 2
    $('#probe').hidden = !this.status?.probe
    $('output').textContent = message
    $('figure').dataset.state = profile?.state || ''
    $('h2').textContent = profile ? states[profile.state] : busy ? 'Sprawdzam…' :
      this.status ? 'Brak profili VPN' : local ? 'Brak odczytu' : 'Tryb offline'
    $('#subtitle').textContent = profile ? select.selectedOptions[0].textContent +
      (this.status.control ? '' : ' · Tylko podgląd') : busy ? '' : this.status ?
      'Dodaj profil w ustawieniach Maca.' :
      'Aby sprawdzić VPN Maca, otwórz pulpit z lokalnego serwera SumiOS uruchomionego z opcją --vpn-only.'
    const buttons = $('#buttons')
    buttons.replaceChildren()
    const add = (title, fn) => {
      const button = document.createElement('button')
      button.textContent = title
      button.onclick = fn
      buttons.append(button)
      return button
    }
    if (this.status?.control && profile) {
      for (const action of profile.actions) {
        if (!Object.hasOwn(actions, action)) continue
        add(actions[action], () => {
          if (action === 'open' || confirm(actions[action] + ' profil „' + select.selectedOptions[0].textContent + '” na Macu? Zmiana może przerwać dostęp do sieci.')) {
            this.request('action', { action, id: profile.id })
          }
        }).className = 'primary'
      }
    }
    this.shadowRoot.querySelectorAll('button,select').forEach(el => el.disabled = busy)
  }

  async request(kind, body = {}) {
    if (!local) return this.render()
    if (this.pending) return
    clearTimeout(this.timer)
    const controller = this.pending = new AbortController()
    const timeout = setTimeout(() => controller.abort(), 15000)
    const reading = kind === 'status'
    this.render(({ status: 'Odczytuję stan…', action: 'Wysyłam polecenie…', probe: 'Sprawdzam połączenie TLS…' })[kind])
    let message = ''
    try {
      const response = await fetch('/vpn/' + kind, {
        signal: controller.signal, cache: 'no-store', redirect: 'error', referrerPolicy: 'no-referrer',
        ...(reading ? {} : { method: 'POST', headers: { 'Content-Type': 'application/json',
          'X-VPN-Token': this.status.token }, body: JSON.stringify(body) })
      })
      if (!response.ok) throw Error()
      const data = await response.json()
      if (reading) {
        if (!Array.isArray(data.profiles) || !data.profiles.every(p => Object.hasOwn(states, p.state) &&
          typeof p.id === 'string' && typeof p.name === 'string' && Array.isArray(p.actions))) throw Error()
        this.status = data
        this.time = new Date().toLocaleTimeString('pl-PL')
      } else if (kind === 'probe') {
        message = data.ok ? 'Połączenie TLS działa.' : 'Nie udało się potwierdzić połączenia TLS.'
      } else if (!data.ok) throw Error()
      else message = 'Polecenie przyjęte. Sprawdzam stan…'
    } catch {
      if (reading) this.status = this.time = null
      else message = 'Brak potwierdzenia z serwera. Odśwież stan i spróbuj ponownie.'
    } finally {
      clearTimeout(timeout)
      this.pending = null
      if (this.isConnected) {
        this.render(message)
        if (kind === 'action') this.timer = setTimeout(() => this.resume(), 1200)
      }
    }
  }
})
