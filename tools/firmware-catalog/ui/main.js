const el = id=>document.getElementById(id);
const make = (name,content='',klass='')=>{
  const node=document.createElement(name);
  if(content) node.textContent=content;
  if(klass) node.className=klass;
  return node;
};
const screenReader=el('spoken');
const encoder=new TextEncoder();
const context=el('screen').getContext('2d',{alpha:false});
let flow, wasm, displayed, cardKey, lastContext, checkEpoch=0;
const reduce=matchMedia('(prefers-reduced-motion: reduce)');
function showHelp(title,text) {
  if(lastContext===title+text) return;
  lastContext=title+text;
  el('contextTitle').textContent=title;
  el('explain').textContent=text;
}
function actionArea(label,box,act) {
  const b=make('button');
  b.setAttribute('aria-label',label);
  const [x,y,w,h]=box;
  Object.assign(b.style,{left:x/2.4+'%',top:y/1.35+'%',width:w/2.4+'%',height:h/1.35+'%'});
  b.onclick=act;
  el('hits').append(b);
}
function display(m) {
  const {p,list,top,items,active,lines,params}=descriptor(m);
  const data=new Uint8Array(wasm.memory.buffer,wasm.strings(),12*256);
  data.fill(0);
  lines.forEach((s,i)=>{ if(s)encoder.encodeInto(s,data.subarray(i*256,i*256+255)) });
  const ptr=wasm.draw(...params);
  const pixels=new Uint8ClampedArray(wasm.memory.buffer,ptr,240*135*4);
  context.putImageData(new ImageData(pixels,240,135),0,0);
  if(displayed?.p!==p || displayed.top!==top) {
    displayed={p,top};
    el('hits').replaceChildren();
    items.forEach((item,i)=>{
      const area=list?[44,29+i*26,192,26]:[4+i*121,105,items.length===1?232:111,26];
      actionArea(item.label,area,()=>{
        if(m.page!==p || m.job)return;
        m.move(top+i);
        m.key('Enter');
        document.querySelector('.plate').focus({preventScroll:true});
      });
    });
    if(p.mode===3) actionArea('Wybór systemu',[29,96,185,39],()=>m.key('Escape'));
  }
  const speech=[p.title,p.body,p.note,active?.label,active?.value].filter(Boolean).join('. ');
  if(screenReader.textContent!==speech) screenReader.textContent=speech;
  showHelp(list?active.label:p.title,active?.detail||p.help||p.body||'');
  el('wifi').setAttribute('aria-checked',!!m.wifi);
  el('wifiState').textContent=m.wifi||'Rozłączono';
  el('sd').setAttribute('aria-checked',m.sd);
  el('sdState').textContent=m.sd?sizePL(m.free)+' wolne':'Wyjęta';
  el('guest').textContent=m.guest?.name||'Brak';
  el('scenario').value=m.scenario;
  const writing=m.job==='install'||m.job==='remove';
  for(const id of ['wifi','sd','restart','scenario'])el(id).disabled=writing;
  el('choose').disabled=!m.sd||!!m.job;
  const k=[m.sd,m.part?.bin,m.files.map(f=>inCard(f)+' '+f.hash).join(),m.added.length,m.job].join('|');
  if(k!==cardKey) {
    cardKey=k;
    renderFiles(m);
  }
}
function renderFiles(m) {
  const ul=el('fileList');
  ul.replaceChildren();
  if(!m.sd) {
    ul.append(make('li','Włóż kartę w ustawieniach symulatora.','file'));
    return;
  }
  const items=[...m.files,...(m.part?[m.part]:[])];
  for(const item of items) {
    const dir=item.bin?'/firmware/':'/apps/';
    const li=make('li','','file');
    const path=make('span','','path');
    path.append(make('span',dir),document.createTextNode(item.bin||item.app));
    const source=item===m.part?'Plik roboczy':m.added.includes(item)?'Dodano do apek':
                 item.download?'Pobrano w symulatorze':item.hash?'Plik lokalny':'Przykładowy plik';
    li.append(path,make('span',source,'source'),make('span',sizePL(item.bytes),'size'));
    if(item!==m.part){
      const b=make('button','Wybierz');
      b.setAttribute('aria-label','Wybierz '+(item.bin||item.app));
      b.disabled=!!m.job;
      b.onclick=()=>{
        m.open(item,()=>m.local(item.bin?'bin':'app',item));
        focusDevice();
      };
      li.append(b);
    }
    ul.append(li);
  }
}
function focusDevice() {
  const plate=document.querySelector('.plate');
  plate.focus({preventScroll:true});
  if(plate.getBoundingClientRect().top<0 || plate.getBoundingClientRect().bottom>innerHeight)
    plate.scrollIntoView({block:'center',behavior:reduce.matches?'instant':'smooth'});
}
function reset(scenario) {
  checkEpoch++;
  el('diagnostic').hidden=true;
  el('input').value='';
  flow.reset(scenario);
}
function tab(lab) {
  el('sim').hidden=lab;el('lab').hidden=!lab;
  el(lab?'simulation':'evidence').removeAttribute('aria-current');
  el(lab?'evidence':'simulation').setAttribute('aria-current','page');
  scrollTo(0,0);
}
function results() {
  const n=CATALOG.firmware.length;
  el('current').textContent='Nasz katalog ('+n+')';
  el('intro').textContent='Wyniki kontroli plików i próby wgrywania na wirtualnej pamięci flash. Żaden z poniższych systemów nie został tu uruchomiony na sprzęcie.';
  const states={reference:'Tylko do analizy',needs_device:'Czeka na test ADV',withdrawn:'Wycofany',
                incompatible:'Niezgodny',approved:'Zatwierdzony',needs_review:'Do zatwierdzenia'};
  for(const r of REPORT) {
    const detail=make('details');
    const title=make('summary');
    const name=make('div');
    name.append(make('h3',r.name),make('small',r.version));
    const cell=(value,label)=>{
      const c=make('div',value);c.append(make('small',label));return c;
    };
    const q=r.probe;
    title.append(name,cell(states[r.state],q.virtual_install_remove?'Zapis i usunięcie OK':'Kontrola nieudana'),
      cell(sizePL(r.bytes),'Plik .bin'),cell(q.error?'—':sizePL(q.flash_bytes),q.error?'Brak planu':'Flash · '+q.app_pages+' str. apek'));
    const info=make('div','','info');
    const link=make('a','Źródło pliku na GitHubie ↗');
    link.href=r.source;
    link.target='_blank';link.rel='noopener noreferrer';
    const hashes=make('p');
    hashes.append(make('code',r.asset),make('br'),make('code','SHA-256  '+r.sha256));
    info.append(make('p',r.note),hashes,link);
    detail.append(title,info);
    el('results').append(detail);
  }
  el('preview').textContent=JSON.stringify(CATALOG,null,2);
}
const binErrors=['','To nie jest obraz firmware.','Inny układ niż ESP32-S3.','Uszkodzony lub niepełny obraz.',
                 'Obraz jest zaszyfrowany.','Nieobsługiwany układ obrazu.','Obraz nie mieści się we flash.'];
function diagnostic(text,hint='') {
  const block=el('diagnostic');
  block.hidden=false;
  block.replaceChildren(document.createTextNode(text));
  if(hint)block.append(make('small',hint));
}
async function inspectFile(file) {
  if(!file || !flow.sd || flow.job) return;
  const revision=++checkEpoch;
  const name=file.name;
  if(!/\.(bin|app)$/i.test(name)) return diagnostic('Wybierz plik .bin lub .app.');
  if(!file.size || file.size>8388608) return diagnostic('Plik jest pusty lub przekracza limit symulatora 8 MiB.');
  if(encoder.encode(name).length>63 || /[\u0000-\u001f\u007f\/\\:<>?*|"\u200b-\u200f\u202a-\u202e\u2066-\u2069]/u.test(name))
    return diagnostic('Skróć nazwę do 63 bajtów i usuń znaki specjalne.');
  if(flow.files.some(f=>(f.bin||f.app).toLowerCase()===name.toLowerCase()))
    return diagnostic('Na wirtualnej karcie jest już taki plik. Wybierz inną nazwę.');
  if(flow.files.filter(f=>f.hash).length>=24) return diagnostic('W tej próbie można sprawdzić 24 pliki. Wybierz „Od nowa”.');
  diagnostic('Sprawdzam '+name+'…');
  try {
    const bytes=await file.arrayBuffer();
    const digest=new Uint8Array(await crypto.subtle.digest('SHA-256',bytes));
    const hash=Array.from(digest,b=>b.toString(16).padStart(2,'0')).join('');
    if(revision!==checkEpoch)return;
    if(!flow.sd||flow.job) return diagnostic('Stan karty się zmienił. Spróbuj ponownie.');
    const item={bytes:file.size,hash};
    const copy=new Uint8Array(wasm.memory.buffer,wasm.bytes(),file.size);
    let summary='';
    try {
      copy.set(new Uint8Array(bytes));
      if(/\.bin$/i.test(name)){
        const e=wasm.check_bin(file.size);
        if(e) return diagnostic(binErrors[e]||'Nie można odczytać obrazu.','SHA-256  '+hash);
        item.bin=name;item.name=name.slice(0,-4);item.flash_bytes=wasm.room();item.app_pages=wasm.pages();
        summary='Struktura obrazu jest poprawna. Zajmie '+sizePL(item.flash_bytes)+' we flash. Liczba stron apek wynosi '+item.app_pages+'.';
        const found=REPORT.find(r=>r.sha256===hash);
        if(found?.state==='reference') summary+=' To instalator innego firmware. Może nadpisać SumiOS.';
      } else {
        const e=wasm.check_app(file.size);
        if(e) return diagnostic(e===2?'Rozmiar lub suma CRC pakietu jest błędna.':'Nieprawidłowy nagłówek apki SumiOS.','SHA-256  '+hash);
        const id=new Uint8Array(wasm.memory.buffer,wasm.app_id(),16);
        item.id=new TextDecoder().decode(id.subarray(0,id.indexOf(0)));
        item.app=name;
        summary='Nagłówek i CRC pakietu '+item.id+' są poprawne. Na urządzeniu obowiązuje kontrola uprawnień i zgodności z API.';
      }
    } finally { copy.fill(0); }
    flow.files.push(item);
    diagnostic(summary,'Plik dodano tylko do symulacji. Kontrola nie potwierdza bezpieczeństwa ani działania. SHA-256  '+hash);
    display(flow);
  } catch(e) { if(revision===checkEpoch)diagnostic('Nie udało się odczytać lub sprawdzić pliku.'); }
}
function events() {
  el('reset').onclick=()=>reset('normal');
  el('scenario').onchange=e=>reset(e.target.value);
  el('wifi').onclick=()=>flow.toggleWifi();
  el('sd').onclick=()=>flow.toggleSD();
  el('restart').onclick=()=>{flow.reboot();focusDevice()};
  el('evidence').onclick=()=>tab(true);
  el('simulation').onclick=()=>tab(false);
  el('tryActual').onclick=()=>{tab(false);reset('real');flow.wifi='Dom';flow.online();focusDevice()};
  el('choose').onclick=()=>el('input').click();
  el('input').onchange=e=>{inspectFile(e.target.files[0]);e.target.value=''};
  const area=el('files');
  area.ondragover=e=>{e.preventDefault();area.classList.add('drag')};
  area.ondragleave=()=>area.classList.remove('drag');
  area.ondrop=e=>{e.preventDefault();area.classList.remove('drag');inspectFile(e.dataTransfer.files[0])};
  const keys=new Map();
  for(const b of document.querySelectorAll('.keys button')) {
    keys.set(b.dataset.key,b);
    b.onclick=()=>{flow.key(b.dataset.key);document.querySelector('.plate').focus({preventScroll:true})};
  }
  document.addEventListener('keydown',e=>{
    if(el('sim').hidden || e.ctrlKey||e.altKey||e.metaKey||!keys.has(e.key))return;
    if(e.target.matches('select,input') || (e.target.closest('button,a,summary')&&e.key==='Enter'))return;
    e.preventDefault();
    if(e.repeat && (e.key==='Enter'||e.key==='Escape'))return;
    keys.get(e.key).classList.add('down');
    flow.key(e.key);
  });
  document.addEventListener('keyup',e=>keys.get(e.key)?.classList.remove('down'));
  window.addEventListener('blur',()=>keys.forEach(b=>b.classList.remove('down')));
}
async function start(){
  results();
  const module=await WebAssembly.instantiate(Uint8Array.from(atob(WASM),ch=>ch.charCodeAt(0)),{});
  wasm=module.instance.exports;
  flow=new Flow(display,wasm.quick_step);
  events();
  document.body.dataset.ready='true';
}
start().catch(e=>{
  el('crash').hidden=false;
  el('crash').textContent='Nie można otworzyć symulatora. Użyj przeglądarki z obsługą WebAssembly.';
  console.error(e);
});
