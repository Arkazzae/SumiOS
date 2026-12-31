/* Only fictional fixtures can be downloaded in the demo. Uploaded data is
   checked in Wasm and immediately discarded. No device or network APIs. */
const EXAMPLES = [
  {id:'orbita', name:'Orbita', version:'1.2', purpose:'Mapa nocnego nieba', bytes:1540096, flash_bytes:2662400, app_pages:2, returns:2},
  {id:'fala', name:'Fala', version:'2.0', purpose:'Generator fal dźwiękowych', bytes:989184, flash_bytes:1998848, app_pages:0, returns:0},
  {id:'piksel', name:'Piksel', version:'1.1', purpose:'Edytor grafiki pikselowej', bytes:2396160, flash_bytes:4915200, app_pages:36, returns:12}
];
const GUEST = {id:'zegar',name:'Zegar',bin:'zegar.bin',bytes:1212416,flash_bytes:2293760,app_pages:0};
const SD_FREE = 62914560;
const SHARE = 'System dostanie dostęp do całej pamięci, w tym haseł Wi-Fi i danych na karcie.';
const numberPL = (n,decimals) => (n).toLocaleString('pl-PL',{minimumFractionDigits:decimals, maximumFractionDigits:decimals});
const sizePL = n => n<1048576 ? numberPL(n/1024,0)+' KiB' : numberPL(n/1048576,1)+' MiB';
const inCard = item => item.bin ? '/firmware/'+item.bin : '/apps/'+item.app;
const exampleFile = f => ({...f,bin:f.id+'-'+f.version+'.bin',download:true});
const row = (label,value,act,detail='') => ({label,value,act,detail});
const choice = (label,act) => ({label,act});
const RAIL = {file:0, read:1, write:2, ready:4, running:5, broken:11};
const primary = 'SumiOS uruchamia się domyślnie. Podczas startu naciśnij Esc, aby ponownie wybrać system.';
const owned = 'W katalogu online pokazujemy wyłącznie wersje sprawdzone przez zespół SumiOS na danym modelu.';

class Flow {
  constructor(onChange, decide) {
    this.decide=decide;
    this.onChange=onChange;
    this.serial=0;
    this.reset();
  }
  reset(scenario='normal') {
    this.stop();
    this.scenario=scenario;
    this.source='boot';
    this.sd=true;
    this.wifi='';
    this.slotB=scenario==='slot';
    this.guest=scenario==='existing'?GUEST:null;
    this.appsAllowed=false;
    this.added=[];
    this.files=[
      {id:'moj',name:'Mój system',bin:'moj-os.bin',bytes:1167360,flash_bytes:2400256,app_pages:0,returns:0},
      {id:'stoper',name:'Stoper',app:'stoper.app',bytes:41600}
    ];
    this.free=scenario==='full'?0:SD_FREE;
    this.root('online');
  }
  stop() {
    this.serial++;
    clearTimeout(this.timer);
    clearTimeout(this.idle);
    this.job=null;
    this.part=null;
  }
  present(v) {
    this.stop();
    this.page={index:0, ...v};
    this.onChange(this);
  }
  list(title,options,index,back,help) {
    this.present({mode:0,title,options,index:Math.max(index,0),back,help});
  }
  ask(title,body,note,options,back,help) {
    this.present({mode:1,title,body,note,options,back,help});
  }
  rail(icon,title,body,side,options,back,help) {
    this.present({mode:2,icon,title,body,side,options,back,help});
  }
  error(title,body,back,note='Nic nie wgrano.') {
    this.ask(title,body,note,[choice('Wróć',back)],back,body);
  }
  work(type,duration,back,done,partial=null) {
    const states={
      connect:['Łączenie z Wi-Fi','Otworzę katalog po połączeniu.','Trwa symulacja łączenia z wybraną siecią. Nie wpisuj żadnych haseł.'],
      index:['Pobieranie listy','Sprawdzam podpis SumiOS','Sprawdzamy podpis listy, jej numer oraz zgodność z urządzeniem.'],
      download:['Pobieranie','Zapis na microSD','Do zakończenia kontroli plik pozostaje tymczasowy. Esc anuluje pobieranie.'],
      verify:['Sprawdzanie pliku','Rozmiar i suma SHA-256','Sprawdzamy cały zapisany plik. Dopiero po tej kontroli trafi między pliki .bin.'],
      scan:['Sprawdzanie pliku','Układ i rozmiar','Odczytujemy plik i obliczamy miejsce we flash. Ten krok niczego nie zapisuje.'],
      install:['Wgrywanie','Nie wyłączaj urządzenia','Trwa symulacja zapisu do pamięci flash. Po zakończeniu sam zdecydujesz o uruchomieniu.'],
      remove:['Usuwanie','Nie wyłączaj urządzenia','Usuwamy dodatkowy system i przywracamy miejsce na aktualizacje.'],
      reboot:['SumiOS','Esc otwiera wybór systemu','Naciśnij Esc pod logo. Bez żadnego klawisza uruchomi się SumiOS.']
    };
    const [title,subtitle,help]=states[type];
    const isBoot=type==='reboot';
    this.present({mode:isBoot?3:2, icon:['install','download'].includes(type)?RAIL.write:RAIL.read,
                  title,subtitle,help,options:[],back,percent:0});
    this.job=type;
    this.part=partial;
    const run=this.serial;
    const at=performance.now();
    const update=()=>{
      if(run!==this.serial) return;
      const pct=Math.min(100, Math.floor((performance.now()-at)*100/duration));
      if(pct>=100) return done();
      this.page.percent=pct;
      this.onChange(this);
      this.timer=setTimeout(update,40);
    };
    update();
  }
  move(index) {
    const p=this.page;
    if(index>=0 && index<p.options.length) {
      clearTimeout(this.idle);
      p.index=index;
      if(p.quick) this.quickTimer();
      this.onChange(this);
    }
  }
  key(key) {
    clearTimeout(this.idle);
    const p=this.page;
    const code={Escape:1,Enter:2,ArrowUp:3,ArrowLeft:3,ArrowDown:4,ArrowRight:4}[key];
    if(p.quick) return this.quick(p.index+1,code);
    if(this.job==='reboot' && (code===1||code===2)) return this.quick(0,code);
    if(key==='Escape') return p.back?.();
    if(this.job || !p.options.length) return;
    if(key==='Enter') return p.options[p.index]?.act();
    if(key==='ArrowUp'||key==='ArrowLeft') this.move(p.index-1);
    if(key==='ArrowDown'||key==='ArrowRight') this.move(p.index+1);
  }
  // Only this decision runs in the early path. Network and file actions
  // are destinations dispatched by the authenticated shell.
  facts() {
    return 2 | (this.guest?1:0) | (this.slotB?64:0) |
           (this.files.some(f=>this.sd&&f.bin)?128:0);
  }
  reboot() {
    this.source='boot';
    const end=key=>this.quick(0,key);
    this.work('reboot',this.facts()&129?2000:1500,()=>end(1),()=>end(5));
  }
  quick(state,key=0) {
    const next=this.decide(state,key,this.facts());
    if(next===10 || next>=14) return this.home();
    if(next===11) return this.running();
    if(next===12) {this.source='boot';return this.root('online')}
    if(next===13) return this.settings();
    if(next===5) {
      this.present({mode:2,icon:RAIL.ready,title:'Start za chwilę',body:'Esc wraca do menu',
         side:this.guest.name,options:[],back:()=>this.quick(5,1),help:'Do przekazania sterowania możesz wrócić klawiszem Esc. Później użyj resetu.'});
      this.job='handoff';
      this.timer=setTimeout(()=>this.quick(5,5),950);
      return;
    }
    const option=(n,value,detail)=>row(n,value,()=>{},detail);
    const options=[option('SumiOS','domyślny',primary)];
    if(this.guest && !this.slotB) options.push(option(this.guest.name,'w pamięci',
      'Uruchom drugi system z pamięci. Esc przed startem anuluje wybór. Po starcie użyj przycisku reset.'));
    options.push(option('Katalog i pliki','','Otwórz nasz katalog online, wybierz plik .bin z karty lub dodaj własną apkę .app.'),
                 option('Ustawienia','','Otwórz ustawienia SumiOS. Połączenie Wi-Fi i informacje o pamięci są dostępne po uruchomieniu systemu.'));
    this.present({mode:0,quick:true,title:'Rozruch',options,index:next-1,back:()=>this.home(),
         help:'Po 10 sekundach bezczynności uruchomi się SumiOS.'});
    this.quickTimer();
  }
  quickTimer() {
    clearTimeout(this.idle);
    this.idle=setTimeout(()=>this.quick(this.page.index+1,5),10000);
  }
  settings(index=0) {
    const back=()=>this.quick(this.guest?4:3);
    const memory=()=>this.ask('Pamięć','Flash 8 MiB. '+(this.guest?'Drugi system zajmuje '+sizePL(this.guest.flash_bytes)+'.':'Drugi system nie zajmuje miejsca.'),
      this.sd?'Na karcie wolne '+sizePL(this.free):'Brak karty.',[choice('Wróć',()=>this.settings(1))],
      ()=>this.settings(1),'Dane przykładowe. Formatowanie jest wyłączone w symulatorze.');
    this.list('Ustawienia',[
      row('Wi-Fi',this.wifi||'wył.',()=>{this.wifi=this.wifi?'':'Dom';this.settings()},'Enter zmienia połączenie w symulatorze.'),
      row('Pamięć','',memory,'Sprawdź, ile miejsca pozostało na dodatkowy system i na karcie.'),
      row('Wybór systemu','',()=>{this.source='settings';this.root('online')},'Te same pliki i ten sam katalog dostępne z Ustawień.')
    ],index,back,'Wybrane ustawienia SumiOS.');
    this.page.settings=true;
  }
  home() {
    this.rail(RAIL.ready,'SumiOS działa',this.added.length?'Dodano apki • '+this.added.length:'Ustawienia','',
        [choice('Wybór systemu',()=>this.root('home'))],null,primary);
  }
  root(active='home') {
    const entries = new Map();
    entries.set('home',row('SumiOS','domyślny',()=>this.home(),primary));
    if(this.guest) entries.set('guest',row(this.guest.name,'w pamięci',()=>this.guestMenu(),
       'Zainstalowany system możesz uruchomić bez karty. Reset przywraca SumiOS. Możesz też usunąć ten system.'));
    entries.set('online',row('Katalog online','',()=>this.online(),
       this.wifi?owned:'Połącz się z Wi-Fi, żeby zobaczyć naszą listę. Pobierz plik na kartę i zdecyduj, kiedy go wgrać.'));
    entries.set('sd',row('Wgraj z karty','.bin',()=>this.local('bin'),
       'Wybierz własny plik z /firmware. SumiOS sprawdzi go lokalnie. Wi-Fi i wpis w katalogu nie są potrzebne.'));
    entries.set('app',row('Własne apki','.app',()=>this.local('app'),
       'Wybierz pakiet z /apps. Zgodę na apki spoza Sklepu można włączyć od razu. Każda kompilacja wymaga potwierdzenia.'));
    const up=()=>this.source==='settings'?this.settings(2):this.quick(this.guest?3:2);
    this.list('Wybór systemu',[...entries.values()],[...entries.keys()].indexOf(active),up,primary);
  }
  toggleWifi() {
    this.wifi=this.wifi?'':'Dom';
    if(['index','connect','download','verify'].includes(this.job) || this.page.online) {
      if(!this.wifi) return this.error('Brak połączenia','Połącz się ponownie lub wybierz plik z karty.',()=>this.online(),'Pliki na karcie są bez zmian.');
      return this.online();
    }
    if(this.page.settings) return this.settings(this.page.index);
    if(this.page.title==='Wybór systemu') return this.root(['home',...(this.guest?['guest']:[]),'online','sd','app'][this.page.index]);
    this.onChange(this);
  }
  toggleSD() {
    this.sd=!this.sd;
    if(!this.sd && (['download','verify','scan'].includes(this.job) || this.page.card))
      return this.noCard(()=>this.root('sd'));
    this.onChange(this);
  }
  noCard(back) {
    this.error('Brak karty','Włóż kartę microSD, aby zapisać albo otworzyć plik.',back,'Katalog można przeglądać bez karty.');
  }
  online() {
    const back=()=>this.root('online');
    if(!this.wifi) {
      const connect=ssid=>this.work('connect',650,()=>this.online(),()=>{
        if(this.scenario==='lost') return this.error('Nie połączono','Sprawdź sieć Wi-Fi i spróbuj ponownie.',()=>this.online());
        this.wifi=ssid;this.online();
      });
      this.list('Połącz z Wi-Fi',['Dom','Pracownia'].map(n=>row(n,'2,4 GHz',()=>connect(n))),0,back,
        'Wybierz sieć. Prawdziwy Cardputer skorzysta z ustawień Wi-Fi. Tu połączenie z obiema sieciami jest symulowane.');
      this.page.online=true;
      return;
    }
    this.work('index',480,back,()=>{
      if(this.scenario==='lost') return this.error('Sieć niedostępna','Nie udało się pobrać katalogu. Własne pliki działają offline.',back);
      if(this.scenario==='signature') return this.error('Błędny podpis','Nie można potwierdzić, że lista pochodzi od SumiOS.',back,'Pobieranie jest zablokowane.');
      this.catalog();
    });
  }
  catalog(index=0) {
    if(!this.wifi) return this.online();
    const back=()=>this.root('online');
    const items=this.scenario==='real'?CATALOG.firmware:EXAMPLES;
    if(!items.length) return this.ask('Katalog online','Brak zatwierdzonych systemów dla tego modelu.','Możesz użyć pliku z karty.',
      [choice('Wróć',back),choice('Z karty',()=>this.local('bin',null,()=>this.catalog()))],back,
      'To zawartość naszego szkicu JSON. Udostępnimy pierwszą wersję po testach na prawdziwym Cardputerze ADV.');
    this.list('Katalog online',items.map((f,i)=>row(f.name,this.cached(f)?'na SD':sizePL(f.bytes),
      ()=>this.detail(f,i), f.purpose+'. Wersja '+f.version+'. '+(f.tested_on?'Test ADV z '+f.tested_on+'.':'Przykładowa pozycja w symulatorze.'))),index,back,owned);
    this.page.online=true;
  }
  cached(f) {
    const name=exampleFile(f).bin;
    return this.files.find(item=>item.download && item.bin===name && item.sha256===f.sha256);
  }
  detail(f,index) {
    if(!this.wifi) return this.online();
    const back=()=>this.catalog(index);
    const here=this.cached(f);
    const select=()=>here?this.scan(here,()=>this.detail(f,index)):this.download(f,index);
    this.ask(f.name+' '+f.version,f.purpose+'. Plik '+sizePL(f.bytes)+'. Po wgraniu '+sizePL(f.flash_bytes)+'.',
       here?'Plik jest już na karcie.':f.tested_on?'Test ADV · '+f.tested_on:'Przykład dla Cardputer ADV',
       [choice('Wróć',back),choice(here?'Otwórz plik':'Pobierz',select)],back,
       here?'Możesz otworzyć zapisany plik bez ponownego pobierania.':'Zapisz w '+inCard(exampleFile(f))+'. Po pobraniu możesz wrócić do SumiOS lub przejść do wgrywania.');
    this.page.index=1; this.page.online=true;
    this.onChange(this);
  }
  download(f,index) {
    const back=()=>this.detail(f,index);
    if(!this.wifi) return this.online();
    if(!this.sd) return this.noCard(back);
    if(this.free<f.bytes) return this.error('Brak miejsca','Do zapisu na microSD potrzeba '+sizePL(f.bytes)+'.',back,'Zwolnij miejsce i spróbuj ponownie.');
    const dest=exampleFile(f);
    if(this.files.some(item=>item.bin?.toLowerCase()===dest.bin.toLowerCase()))
      return this.error('Plik już istnieje','Na karcie jest własny plik o tej nazwie. Zmień jego nazwę.',back,'Nic nie nadpisano.');
    const partial={...dest,bin:dest.bin+'.part'};
    this.work('download',1600,back,()=>this.work('verify',480,back,()=>{
      if(this.scenario==='hash')
        return this.error('Błąd pobierania','Suma SHA-256 jest inna niż w katalogu. Usunięto kopię roboczą.',back,'Inne pliki pozostały na karcie.');
      this.files.push(dest);
      this.free-=dest.bytes;
      const saved=()=>{
        this.rail(RAIL.file,'Plik na karcie',dest.bin,sizePL(dest.bytes),
          [choice('Później',()=>this.root('sd')),choice('Wgraj',()=>this.scan(dest,saved))],
          ()=>this.sd?this.catalog(index):this.root('sd'),'Zapisano '+inCard(dest)+'. Plik jest dostępny bez internetu. Pamięć flash pozostaje bez zmian.');
        this.page.card=true;
      };
      saved();
    },partial),partial);
  }
  local(kind,selected=null,exit=null) {
    const firmware=kind==='bin';
    const back=exit||(()=>this.root(firmware?'sd':'app'));
    if(!this.sd) return this.noCard(back);
    const files=this.files.filter(f=>f[kind]);
    if(!files.length) return this.error('Pusty folder',firmware?'Umieść plik .bin w /firmware.':'Umieść pakiet .app w /apps.',back);
    const items=files.map(f=>row(f[kind],sizePL(f.bytes),()=>this.open(f,()=>this.local(kind,f,exit)),
      inCard(f)+(f.download?' · Pobrano w symulatorze z przykładowego katalogu.':' · Własny plik. Działa bez połączenia z siecią.')));
    this.list(firmware?'Wgraj z karty':'Własne apki',items,files.indexOf(selected),back,'Wybierz plik.');
    this.page.card=true;
  }
  open(f,back) {
    if(!this.sd) return this.noCard(back);
    if(f.app) return this.app(f,back);
    this.scan(f,back);
  }
  scan(f,back) {
    if(!this.sd) return this.noCard(back);
    this.work('scan',520,back,()=>this.plan(f,back));
  }
  plan(f,back) {
    const here=()=>this.plan(f,back);
    const next=()=>{
      if(this.slotB) {
        this.ask('Najpierw restart','SumiOS musi przejść na partycję A. Po restarcie wrócisz tutaj.','Jeszcze nic nie wgrano.',
          [choice('Anuluj',here),choice('Restart',()=>{this.slotB=false;this.scan(f,back)})],here,'Zanim zajmiemy partycję B, aktywny SumiOS musi przenieść się do A.');
      } else if(this.scenario==='noBackup'&&f.app_pages>0) {
        this.error('Brak kopii apek','Zrób kopię apek na karcie. Inaczej utracisz je przy wgrywaniu.',here,'W symulacji wstrzymano zapis.');
      } else if(this.guest) {
        this.ask('Zastąpić system?',this.guest.name+' i jego dane zostaną usunięte z pamięci.','Plik na karcie zostanie.',
          [choice('Anuluj',here),choice('Dalej',()=>this.warning(f,back,next))],here,
          'We flash obok SumiOS mieści się jeden dodatkowy system. Jego wymiana usuwa poprzedni razem z danymi.');
      } else return this.warning(f,back,here);
      this.page.card=true;
    };
    const apps=f.returns?f.returns===2?'2 apki wrócą z karty':f.returns+' apek wróci z karty':
      f.app_pages?'Strony apek · '+f.app_pages:'Apki zostają w pamięci';
    this.rail(RAIL.file,f.bin,apps,sizePL(f.flash_bytes),[choice('Wróć',back),choice('Dalej',next)],back,
      (f.download?'Pobrano z katalogu demonstracyjnego. ':'Własny plik spoza katalogu. ')+
      'We flash zajmie '+sizePL(f.flash_bytes)+'. Liczba zajętych stron apek wynosi '+f.app_pages+'. Aktualizacja SumiOS będzie wymagać usunięcia systemu.');
    this.page.card=true;
  }
  warning(f,back,previous) {
    const cancel=()=>this.plan(f,back);
    const go=()=>{
      if(!this.sd) return this.noCard(back);
      this.work('install',1300,null,()=>{
        this.guest=f;
        const root=()=>this.root('guest');
        this.rail(RAIL.ready,'Gotowe do startu','Reset wraca do SumiOS',f.name,
          [choice('Później',root),choice('Uruchom',()=>this.launch())],root,'System jest w pamięci symulatora. Uruchom go raz lub zostaw na później.');
      });
    };
    this.ask('Wgrać system?',SHARE,'Zajmie miejsce na aktualizację.',[choice('Anuluj',cancel),choice('Wgraj',go)],previous,
      'Wybierz Wgraj tylko wtedy, gdy ufasz źródłu. Sprawdzenie struktury pliku nie dowodzi, że program jest bezpieczny.');
    this.page.card=true;
  }
  guestMenu() {
    const back=()=>this.root('guest');
    this.rail(RAIL.ready,this.guest.name,'Po resecie wróci SumiOS',sizePL(this.guest.flash_bytes),
      [choice('Uruchom',()=>this.launch()),choice('Usuń',()=>this.remove())],back,
      'Po jednorazowym rozruchu możesz wrócić do SumiOS przyciskiem reset. Usunięcie systemu zwalnia miejsce na aktualizację.');
  }
  launch() {this.quick(2,2)}
  running() {
    this.rail(RAIL.running,this.guest.name,'Drugi system działa',this.guest.name,
       [choice('Reset do SumiOS',()=>this.reboot())],()=>this.reboot(),
       'To symulacja. Drugi system przejąłby urządzenie. W prawdziwym urządzeniu użyj resetu, żeby wrócić do SumiOS.');
  }
  remove() {
    const back=()=>this.guestMenu();
    this.ask('Usunąć system?','Zniknie też to, co zapisał. Odzyskasz miejsce na aktualizację.','Pliki na microSD zostaną.',
      [choice('Anuluj',back),choice('Usuń',()=>this.work('remove',740,null,()=>{this.guest=null;this.root('home')}))],back,
      'Następna aktualizacja SumiOS będzie mogła skorzystać ze zwolnionej partycji.');
  }
  app(f,back) {
    if(!this.appsAllowed) {
      this.ask('Własne apki','Włączyć apki spoza Sklepu? Mogą czytać hasła i dane na karcie.','Pytaj o każdą kompilację.',
        [choice('Anuluj',back),choice('Włącz',()=>{this.appsAllowed=true;this.app(f,back)})],back,
        'To skrót do obecnej opcji w Ustawieniach. Włączenie jej nie zatwierdza jeszcze żadnej aplikacji.');
    } else if(this.added.includes(f)) {
      this.ask('Dodano do apek',f.app+' jest na liście aplikacji SumiOS.','Drugi system pozostał bez zmian.',
        [choice('Wróć do listy',back)],back,'Dodano wyłącznie do symulatora. Zmiana pliku wymaga ponownej zgody.');
    } else {
      this.ask('Zezwolić apce?',f.app+' otrzyma pełny dostęp do urządzenia.','Tylko ta kompilacja.',
        [choice('Anuluj',back),choice('Dodaj',()=>{this.added.push(f);this.app(f,back)})],back,
        'Import z /apps korzysta z mechanizmu apek SumiOS. Zgody na serwery i ograniczenia aplikacji z kontami nadal obowiązują.');
    }
    this.page.card=true;
  }
}

function descriptor(m){
  const p=m.page;
  const list=p.mode===0;
  const top=list?Math.max(0,p.index-3):0;
  const items=p.options.slice(top,top+4);
  const active=p.options[p.index];
  const body=p.percent===undefined?p.body:p.percent+' %';
  const lines=list?[p.title,...items.flatMap(f=>[f.label,f.value])]:
    [p.title,body,p.subtitle||p.note,items[0]?.label,items[1]?.label,p.side];
  return {p,list,top,items,active,lines,params:[p.mode,p.index-top,items.length,Number(!!m.wifi),p.icon||0,p.percent||0]};
}
