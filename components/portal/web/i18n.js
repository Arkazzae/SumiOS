// The page's texts in Polish and English, chosen by the device's language. Polish comes first.

export const PL = {
  store: 'Sklep', shopAll: 'Wszystkie', shopMine: 'Moje', shopSearch: 'Szukaj aplikacji',
  shopSort: 'Sortowanie', shopSorts: ['Nazwa A–Z', 'Nazwa Z–A', 'Najmniejsze', 'Największe'],
  shopEmpty: 'Brak wyników', shopNone: 'W tym katalogu nie ma Twoich aplikacji.',
  shopPrev: 'Poprzednia strona', shopNext: 'Następna strona', shopList: 'Lista aplikacji',
  shopInstalled: 'W bibliotece', shopInstall: 'Zainstaluj', shopUpdate: 'Aktualizuj', shopRemove: 'Usuń',
  shopManage: 'Zarządzaj', shopCheck: 'Sprawdzam ofertę na Cardputerze…', shopWait: 'Pobieram katalog…',
  shopFlash: 'Pamięć wewnętrzna', shopFile: 'Rozmiar pliku', shopCopy: 'Miejsce we flash',
  shopVersion: 'Wersja', shopHave: 'Na urządzeniu', shopTarget: 'Miejsce instalacji',
  shopVerify: 'Przed potwierdzeniem sprawdzisz wersję i miejsce instalacji na urządzeniu.',
  shopSD: 'Przy pierwszym uruchomieniu system skopiuje aplikację z karty do pamięci flash.',
  shopLocal: 'Aplikacja będzie dostępna bez karty microSD.',
  shopDelete: 'Usunąć aplikację z pamięci wewnętrznej? Zapisane dane pozostaną.',
  shopDeleteSD: 'Usunąć aplikację z microSD i jej kopię z pamięci flash? Zapisane dane pozostaną.',
  shopOld: 'Ta wersja wymaga nowszego systemu SumiOS.', shopStop: 'Przerwij',
  shopWriting: 'Zapisuję zmiany…', shopDownloading: 'Pobieram', shopDone: 'Gotowe',
  shopOffline: 'Nie udało się pobrać katalogu. Sprawdź dostęp do internetu.',
  shopBusy: 'Sklep jest zajęty. Zamknij aplikację lub Sklep na urządzeniu i spróbuj ponownie.',
  shopChanged: 'Oferta wygasła lub zmieniła się. Sprawdź ją ponownie.',
  shopCard: 'Sprawdź kartę microSD i wolne miejsce, a następnie ponów próbę.',
  shopForeign: 'Sklep nie może zastąpić ani usunąć tego pliku na karcie.',
  shopFailed: 'Operacja nie powiodła się. Sprawdź stan na urządzeniu.',
  shopStopped: 'Przerwano pobieranie.', shopRoom: 'Brak miejsca w pamięci wewnętrznej.',
  shopFull: 'Biblioteka jest pełna.', shopDamaged: 'Weryfikacja pakietu nie powiodła się.',
  shopLost: 'Nie udało się sprawdzić stanu. Odśwież Sklep przed ponowieniem operacji.',
  shopRefresh: 'Odśwież Sklep', shopBack: 'Wróć', shopLibrary: 'Biblioteka',
  shopTrusted: 'Dla tego systemu przez USB dostępna jest wersja {version} ({size}).',
  shopUSB: 'Przeglądarka pobierze pakiet i wyśle go przez USB. Pozostaw okno Sklepu otwarte.',
  shopFetch: 'Pobieram pakiet w przeglądarce…', shopSend: 'Przesyłam przez USB · {done} / {total}',
  shopUnknown: 'Ten system nie rozpoznaje tej wersji pakietu. Sprawdź aktualizacje SumiOS.',
  shopFetchError: 'Nie udało się pobrać lub zweryfikować pakietu. Sprawdź internet i odśwież Sklep.',
  shopUSBError: 'Przerwano przesyłanie przez USB. Sprawdź kabel i odśwież Sklep.',
  shopUSBStopped: 'Przerwano przesyłanie pakietu.',
  shopDevice: 'Cardputer nie ma dostępu do katalogu. Sprawdź Wi-Fi.',
  settings: 'Ustawienia', prefsTabs: ['Ekran i dźwięk', 'Czas i język', 'Łączność'],
  prefsLight: 'Jasność', prefsVolume: 'Głośność', prefsOff: 'Wygaszanie', prefsNever: 'Nigdy',
  prefsFace: 'Tarcza', prefsIcons: 'Ikony', prefsStyles: ['Klasyczne', 'Kolor (ciemny)', 'Kolor (jasny)'],
  prefsFaces: ['Klasyczny', 'Wielki', 'Dzień', 'Tydzień', 'Miasta', 'Wskazówki', 'Słowami', 'Pogoda', 'Plan dnia'],
  prefsLimit: 'Aby włączyć Always On, wybierz czas wygaszania.',
  prefsCity: 'Strefa czasowa', prefsAuto: 'Czas z sieci', prefs24: 'Zegar 24-godzinny', prefsLang: 'Język urządzenia',
  prefsLangHint: 'Aby zmienić też język Portalu, po zapisaniu odśwież stronę.',
  prefsOn: 'Włączone', prefsDisabled: 'Wyłączone', prefsVpn: 'Niedostępny', prefsPaused: 'Portal jest aktywny',
  prefsNetwork: 'Sieć zmienisz na Cardputerze w Ustawieniach Wi-Fi. Aby użyć VPN, wyłącz Portal na urządzeniu.',
  prefsReload: 'Odśwież', prefsConflict: 'Ustawienia zmieniono na urządzeniu. Odśwież, aby odrzucić swój szkic.',
  prefsReady: 'Połączono', prefsFailed: 'Sprawdź ustawienia i spróbuj ponownie.',
  desk: 'Pulpit',
  connect: 'Połącz',
  connectTitle: 'Połącz',
  connectTitle2: 'z Cardputerem',
  connectLead: 'Na urządzeniu otwórz Ustawienia › Portal. Pojawi się sześciocyfrowy kod. Wpisz go tutaj.',
  codeLegend: 'Kod z ekranu',
  digit: 'Cyfra {n}',
  codeWrong: 'Ten kod nie pasuje. Sprawdź ekran Cardputera.',
  codeShort: 'Wpisz wszystkie sześć cyfr.',
  codeWait: 'Za dużo prób. Spróbuj ponownie za {time}.',
  offline: 'Cardputer nie odpowiada. Sprawdź, czy portal jest włączony.',
  addressTitle: 'Nie otwiera się strona?',
  addressText: 'Wpisz adres z ekranu Cardputera, na przykład http://192.168.1.42.',
  homeTitle: 'Tylko sieć domowa',
  homeText: 'Portal działa po zwykłym HTTP, bez szyfrowania. Nie łącz się z nim w publicznym Wi-Fi.',
  pairing: 'Łączenie',

  screen: 'Ekran na żywo', files: 'Pliki', notes: 'Notatki', paint: 'Rysowanie', dev: 'Tryb deweloperski',
  open: 'Otwórz: {name}',
  openState: '{name}, otwarte', minState: '{name}, zminimalizowane',
  minimize: 'Zminimalizuj', maximize: 'Zmaksymalizuj', restore: 'Przywróć rozmiar', close: 'Zamknij',
  minimizeA: 'Zminimalizuj: {name}', maximizeA: 'Zmaksymalizuj: {name}', restoreA: 'Przywróć rozmiar: {name}',
  closeA: 'Zamknij: {name}',
  dock: 'Dok aplikacji',
  full: 'Pełny ekran', fullOff: 'Wyjdź z pełnego ekranu',
  logout: 'Rozłącz z Cardputerem',
  wifi: 'Wi-Fi: {name}', noWifi: 'Bez Wi-Fi',
  battery: 'Bateria {n}%', charging: 'Bateria {n}%, ładuje się',
  deviceTime: 'Czas z Cardputera, {zone}',

  live: 'na żywo', connecting: 'łączenie', busy: 'dwa inne okna już oglądają', offlineShort: 'bez połączenia',
  liveAlt: 'Ekran Cardputera na żywo',
  kbdOff: 'Steruj klawiaturą', kbdOn: 'Klawiatura steruje',
  kbdHintOn: 'Klawisze idą do Cardputera. Dwa razy Esc oddaje klawiaturę.',
  kbdHintOff: 'Obraz na żywo, 240 × 135',
  shot: 'Zrzut ekranu',
  busyLong: 'Ekran oglądają już dwa inne okna. Spróbuję ponownie za chwilę.',

  card: 'Karta', path: 'Ścieżka',
  newFolder: 'Nowy folder', upload: 'Wyślij pliki',
  colName: 'Nazwa', colSize: 'Rozmiar', colTime: 'Zmieniono', colActions: 'Działania',
  download: 'Pobierz: {name}', rename: 'Zmień nazwę: {name}', remove: 'Usuń: {name}',
  openFolder: 'Otwórz folder {name}',
  folderName: 'Nazwa folderu', newName: 'Nowa nazwa',
  save: 'Zapisz', cancel: 'Anuluj',
  confirmDelete: 'Usunąć {name}?', no: 'Nie', yesDelete: 'Tak, usuń',
  confirmReplace: 'Plik {name} już jest. Zastąpić go?', yesReplace: 'Tak, zastąp',
  dropHint: 'Upuść pliki na to okno, żeby je wysłać.',
  space: '{free} wolne z {total}',
  emptyFolder: 'Ten folder jest pusty.',
  sending: 'Wysyłanie {name}: {p}%',
  sent: 'Wysłano: {name}',
  loading: 'Wczytywanie',
  today: 'dziś, {time}', yesterday: 'wczoraj, {time}',

  e_path: 'Tej nazwy albo tego miejsca nie można użyć.',
  e_path403: 'Ten folder należy do systemu. Można go oglądać, ale nie zmieniać.',
  e_missing: 'Tego już nie ma na karcie.',
  e_exists: 'Taka nazwa już jest.',
  e_not_empty: 'Folder nie jest pusty. Najpierw usuń to, co jest w środku.',
  e_full: 'Na karcie nie ma miejsca.',
  e_card: 'W Cardputerze nie ma karty.',
  e_busy: 'Cardputer jest zajęty. Spróbuj za chwilę.',
  e_offline: 'Cardputer nie odpowiada.',
  e_other: 'Nie udało się ({word}).',
  badName: 'Nazwa nie może być pusta ani zawierać znaków \\ / : * ? " < > |',

  notesCount: { one: '{n} notatka', few: '{n} notatki', many: '{n} notatek', other: '{n} notatki' },
  newNote: 'Nowa', noteTitle: 'Tytuł notatki', noteText: 'Treść notatki', untitled: 'Bez tytułu',
  noteFooter: '{path} · zwykły tekst na karcie', noteNew: 'Nowa notatka, jeszcze nie zapisana',
  saved: 'Zapisano', saving: 'Zapisywanie', unsaved: 'Niezapisane zmiany',
  conflict: 'Ta notatka zmieniła się na Cardputerze ({time}), gdy ją tu edytowałeś.',
  saveCopy: 'Zapisz jako kopię', reload: 'Wczytaj z karty',
  copySuffix: 'kopia', copyNote: 'zmieniona w obu miejscach, {time}',
  noNotes: 'Na karcie nie ma jeszcze notatek.',

  drawingName: 'Nazwa rysunku', newDrawing: 'Nowy', openDrawing: 'Otwórz rysunek',
  drawingN: 'Rysunek {n}',
  undo: 'Cofnij', redo: 'Ponów', photo: 'Wstaw zdjęcie', saveDevice: 'Zapisz na Cardputerze',
  tools: 'Narzędzia', pencil: 'Ołówek', brush: 'Pędzel', spray: 'Spray', fill: 'Wypełnij', eraser: 'Gumka', pick: 'Pipeta',
  colour: 'Kolor', size: 'Grubość',
  canvas: 'Płótno rysunku, 240 na 135 punktów',
  paintHint: 'Rysujesz na tym samym płótnie co Cardputer: 240 × 135 i 16 kolorów. Wstawione zdjęcie dopasuje się do palety.',
  photoDone: 'Zdjęcie dopasowane do 16 kolorów',
  savedAt: 'Zapisano na karcie: {path}',
  refused: 'Tego pliku Rysowanie nie otworzy.',
  drawingTaken: 'Rysunek o tej nazwie już jest. Zmień nazwę.',
  drawingChanged: 'Ten rysunek zmienił się na Cardputerze ({time}).',
  colours: ['czarny', 'biały', 'czerwony', 'pomarańczowy', 'żółty', 'zielony', 'niebieski', 'fioletowy', 'różowy',
    'brązowy', 'błękitny', 'ciemnozielony', 'granatowy', 'cielisty', 'szary', 'grafitowy'],

  devOn: 'Włączony na urządzeniu', devOnText: 'Wi-Fi i tryb zostają po restartach, aż wyłączysz je w Ustawieniach.',
  devOff: 'Wyłączony', devOffText: 'Włącz tryb deweloperski w Ustawieniach na Cardputerze, żeby wgrać system.',
  pushTitle: 'Wgraj system przez Wi-Fi',
  pushText: 'sumios.bin trafia do wolnego gniazda. Jeśli nowy system nie przepracuje 20 s, urządzenie samo wraca do poprzedniego.',
  pick: 'Wybierz sumios.bin',
  pushSending: 'Wysyłanie {name}: {p}%',
  pushConfirm: 'Potwierdź na Cardputerze: Enter instaluje, Esc odrzuca.',
  pushDone: 'Zainstalowano. Cardputer uruchamia nowy system.',
  pushDeclined: 'Odrzucono na urządzeniu albo minęło 60 s.',
  pushLarge: 'Ten plik nie zmieści się w gnieździe systemu.',
  pushOff: 'Tryb deweloperski jest wyłączony.',
  log: 'Dziennik na żywo', pause: 'Wstrzymaj', resume: 'Wznów', logEmpty: 'Czekam na wpisy',
  logClosed: 'Dziennik rozłączony. Łączę ponownie.',
}

export const EN = {
  store: 'Store', shopAll: 'All', shopMine: 'Mine', shopSearch: 'Search apps',
  shopSort: 'Sort by', shopSorts: ['Name A–Z', 'Name Z–A', 'Smallest', 'Largest'],
  shopEmpty: 'No matches', shopNone: 'None of your apps are in this catalogue.',
  shopPrev: 'Previous page', shopNext: 'Next page', shopList: 'App list',
  shopInstalled: 'In library', shopInstall: 'Install', shopUpdate: 'Update', shopRemove: 'Remove',
  shopManage: 'Manage', shopCheck: 'Checking offer on Cardputer…', shopWait: 'Loading catalogue…',
  shopFlash: 'Internal storage', shopFile: 'File size', shopCopy: 'Flash space',
  shopVersion: 'Version', shopHave: 'On device', shopTarget: 'Install location',
  shopVerify: 'Review the version and install location on the device before confirming.',
  shopSD: 'On first launch the system copies the app from the card to flash.',
  shopLocal: 'The app will be available without a microSD card.',
  shopDelete: 'Remove the app from internal storage? Saved data will stay.',
  shopDeleteSD: 'Remove the app from microSD and its copy from flash? Saved data will stay.',
  shopOld: 'This version needs a newer SumiOS.', shopStop: 'Stop',
  shopWriting: 'Saving changes…', shopDownloading: 'Downloading', shopDone: 'Done',
  shopOffline: 'Could not load the catalogue. Check your internet connection.',
  shopBusy: 'Store is busy. Close the app or Store on the device and try again.',
  shopChanged: 'The offer expired or changed. Check it again.',
  shopCard: 'Check the microSD card and free space, then try again.',
  shopForeign: 'Store cannot replace or remove this file on the card.',
  shopFailed: 'Operation failed. Check the device.',
  shopStopped: 'Download stopped.', shopRoom: 'Not enough room in internal storage.',
  shopFull: 'The library is full.', shopDamaged: 'Package verification failed.',
  shopLost: 'Could not check the status. Refresh Store before trying again.',
  shopRefresh: 'Refresh Store', shopBack: 'Back', shopLibrary: 'Library',
  shopTrusted: 'This system offers version {version} ({size}) over USB.',
  shopUSB: 'The browser will download the package and send it over USB. Keep Store open.',
  shopFetch: 'Downloading package in the browser…', shopSend: 'Sending over USB · {done} / {total}',
  shopUnknown: 'This system does not recognise this package version. Check for SumiOS updates.',
  shopFetchError: 'Could not download or verify the package. Check your internet connection and refresh Store.',
  shopUSBError: 'USB transfer interrupted. Check the cable and refresh Store.',
  shopUSBStopped: 'Package transfer stopped.',
  shopDevice: 'Cardputer cannot reach the catalogue. Check Wi-Fi.',
  settings: 'Settings', prefsTabs: ['Display & sound', 'Time & language', 'Connections'],
  prefsLight: 'Brightness', prefsVolume: 'Volume', prefsOff: 'Screen timeout', prefsNever: 'Never',
  prefsFace: 'Watch face', prefsIcons: 'Icons', prefsStyles: ['Classic', 'Color (dark)', 'Color (light)'],
  prefsFaces: ['Classic', 'Big', 'Day', 'Week', 'Cities', 'Hands', 'Words', 'Weather', 'Agenda'],
  prefsLimit: 'Choose a screen timeout to enable Always On.',
  prefsCity: 'Time zone', prefsAuto: 'Network time', prefs24: '24-hour clock', prefsLang: 'Device language',
  prefsLangHint: 'To change the Portal language too, reload the page after saving.',
  prefsOn: 'On', prefsDisabled: 'Off', prefsVpn: 'Unavailable', prefsPaused: 'Portal is active',
  prefsNetwork: 'Change networks in Wi-Fi settings on the Cardputer. To use VPN, turn off Portal on the device.',
  prefsReload: 'Refresh', prefsConflict: 'Device settings changed. Refresh to discard your draft.',
  prefsReady: 'Connected', prefsFailed: 'Check the settings and try again.',
  desk: 'Desktop',
  connect: 'Connect',
  connectTitle: 'Connect',
  connectTitle2: 'to your Cardputer',
  connectLead: 'On the device, open Settings › Portal. A six-digit code appears. Type it here.',
  codeLegend: 'Code from the screen',
  digit: 'Digit {n}',
  codeWrong: 'This code does not match. Check the Cardputer\'s screen.',
  codeShort: 'Type all six digits.',
  codeWait: 'Too many tries. Try again in {time}.',
  offline: 'The Cardputer does not answer. Check that the portal is on.',
  addressTitle: 'The page does not open?',
  addressText: 'Type the address from the Cardputer\'s screen, for example http://192.168.1.42.',
  homeTitle: 'Home network only',
  homeText: 'The portal uses plain HTTP, without encryption. Do not connect to it on public Wi-Fi.',
  pairing: 'Connecting',

  screen: 'Live screen', files: 'Files', notes: 'Notes', paint: 'Paint', dev: 'Developer mode',
  open: 'Open {name}',
  openState: '{name}, open', minState: '{name}, minimised',
  minimize: 'Minimise', maximize: 'Maximise', restore: 'Restore size', close: 'Close',
  minimizeA: 'Minimise {name}', maximizeA: 'Maximise {name}', restoreA: 'Restore size of {name}',
  closeA: 'Close {name}',
  dock: 'App dock',
  full: 'Full screen', fullOff: 'Leave full screen',
  logout: 'Disconnect from the Cardputer',
  wifi: 'Wi-Fi: {name}', noWifi: 'No Wi-Fi',
  battery: 'Battery {n}%', charging: 'Battery {n}%, charging',
  deviceTime: 'Time from the Cardputer, {zone}',

  live: 'live', connecting: 'connecting', busy: 'two other windows are watching', offlineShort: 'not connected',
  liveAlt: 'The Cardputer\'s screen, live',
  kbdOff: 'Control with keyboard', kbdOn: 'Keyboard in control',
  kbdHintOn: 'Keys go to the Cardputer. Esc twice gives the keyboard back.',
  kbdHintOff: 'Live picture, 240 × 135',
  shot: 'Screenshot',
  busyLong: 'Two other windows are already watching the screen. Trying again shortly.',

  card: 'Card', path: 'Path',
  newFolder: 'New folder', upload: 'Send files',
  colName: 'Name', colSize: 'Size', colTime: 'Changed', colActions: 'Actions',
  download: 'Download {name}', rename: 'Rename {name}', remove: 'Delete {name}',
  openFolder: 'Open folder {name}',
  folderName: 'Folder name', newName: 'New name',
  save: 'Save', cancel: 'Cancel',
  confirmDelete: 'Delete {name}?', no: 'No', yesDelete: 'Yes, delete',
  confirmReplace: '{name} is already there. Replace it?', yesReplace: 'Yes, replace',
  dropHint: 'Drop files on this window to send them.',
  space: '{free} free of {total}',
  emptyFolder: 'This folder is empty.',
  sending: 'Sending {name}: {p}%',
  sent: 'Sent: {name}',
  loading: 'Loading',
  today: 'today, {time}', yesterday: 'yesterday, {time}',

  e_path: 'This name or place cannot be used.',
  e_path403: 'This folder belongs to the system. You can look, but not change it.',
  e_missing: 'This is no longer on the card.',
  e_exists: 'That name is taken.',
  e_not_empty: 'The folder is not empty. Delete what is inside first.',
  e_full: 'The card is full.',
  e_card: 'There is no card in the Cardputer.',
  e_busy: 'The Cardputer is busy. Try again shortly.',
  e_offline: 'The Cardputer does not answer.',
  e_other: 'That did not work ({word}).',
  badName: 'A name cannot be empty or hold \\ / : * ? " < > |',

  notesCount: { one: '{n} note', other: '{n} notes' },
  newNote: 'New', noteTitle: 'Note title', noteText: 'Note text', untitled: 'Untitled',
  noteFooter: '{path} · plain text on the card', noteNew: 'New note, not saved yet',
  saved: 'Saved', saving: 'Saving', unsaved: 'Unsaved changes',
  conflict: 'This note changed on the Cardputer ({time}) while you edited it here.',
  saveCopy: 'Save as a copy', reload: 'Load from the card',
  copySuffix: 'copy', copyNote: 'changed in both places, {time}',
  noNotes: 'No notes on the card yet.',

  drawingName: 'Drawing name', newDrawing: 'New', openDrawing: 'Open a drawing',
  drawingN: 'Drawing {n}',
  undo: 'Undo', redo: 'Redo', photo: 'Insert photo', saveDevice: 'Save on the Cardputer',
  tools: 'Tools', pencil: 'Pencil', brush: 'Brush', spray: 'Spray', fill: 'Fill', eraser: 'Eraser', pick: 'Picker',
  colour: 'Colour', size: 'Size',
  canvas: 'Drawing canvas, 240 by 135 pixels',
  paintHint: 'You draw on the same canvas as the Cardputer: 240 × 135 and 16 colours. A photo is fitted to the palette.',
  photoDone: 'Photo fitted to 16 colours',
  savedAt: 'Saved on the card: {path}',
  refused: 'Paint cannot open this file.',
  drawingTaken: 'A drawing with this name exists. Pick another name.',
  drawingChanged: 'This drawing changed on the Cardputer ({time}).',
  colours: ['black', 'white', 'red', 'orange', 'yellow', 'green', 'blue', 'purple', 'pink', 'brown', 'sky blue',
    'dark green', 'navy', 'peach', 'grey', 'graphite'],

  devOn: 'On, on the device', devOnText: 'Wi-Fi and the mode stay on after restarts until you turn them off in Settings.',
  devOff: 'Off', devOffText: 'Turn developer mode on in the Cardputer\'s Settings to send a system.',
  pushTitle: 'Send a system over Wi-Fi',
  pushText: 'sumios.bin goes to the free slot. If the new system does not run for 20 s, the device goes back to the old one.',
  pick: 'Choose sumios.bin',
  pushSending: 'Sending {name}: {p}%',
  pushConfirm: 'Confirm on the Cardputer: Enter installs, Esc declines.',
  pushDone: 'Installed. The Cardputer is starting the new system.',
  pushDeclined: 'Declined on the device, or 60 s went by.',
  pushLarge: 'This file does not fit in the system slot.',
  pushOff: 'Developer mode is off.',
  log: 'Live log', pause: 'Pause', resume: 'Resume', logEmpty: 'Waiting for lines',
  logClosed: 'The log disconnected. Connecting again.',
}

let lang = 'pl'
export const language = () => lang
export function setLanguage(l) {
  lang = l === 'en' ? 'en' : 'pl'
  document.documentElement.lang = lang
}
export const locale = () => (lang === 'en' ? 'en-GB' : 'pl-PL')

export function t(key, vars = {}) {
  let s = (lang === 'en' ? EN : PL)[key] ?? PL[key] ?? key
  if (typeof s === 'object' && !Array.isArray(s) && 'n' in vars)
    s = s[new Intl.PluralRules(locale()).select(vars.n)] ?? s.other
  if (typeof s !== 'string') return s
  return s.replace(/\{(\w+)\}/g, (_, k) => vars[k] ?? '')
}

// The message for an error from the API.
export function errorText(e) {
  if (e.word === 'path' && e.status === 403) return t('e_path403')
  const key = 'e_' + e.word
  return (lang === 'en' ? EN : PL)[key] ? t(key) : t('e_other', { word: e.word })
}

// --- Numbers and times ---

export function size(bytes) {
  const units = ['B', 'KB', 'MB', 'GB', 'TB']
  let i = 0, n = bytes
  while (n >= 1024 && i < units.length - 1) {
    n /= 1024
    i++
  }
  const digits = i === 0 || n >= 100 ? 0 : 1
  return `${new Intl.NumberFormat(locale(), { maximumFractionDigits: digits }).format(n)} ${units[i]}`
}

// Card times and the device's clock are local wall-clock time written as UTC seconds, so they are
// shown with the UTC zone, and "today" is the device's today.
const fmt = (options, s) => new Intl.DateTimeFormat(locale(), { timeZone: 'UTC', ...options }).format(new Date(s * 1000))
export const clock = s => fmt({ hour: '2-digit', minute: '2-digit', hourCycle: 'h23' }, s)
export const longDate = s => fmt({ weekday: 'long', day: 'numeric', month: 'long' }, s)

export function when(s, today) {
  if (!s) return ''
  const day = Math.floor(s / 86400), now = Math.floor(today / 86400)
  if (day === now) return t('today', { time: clock(s) })
  if (day === now - 1) return t('yesterday', { time: clock(s) })
  const sameYear = new Date(s * 1000).getUTCFullYear() === new Date(today * 1000).getUTCFullYear()
  return fmt(sameYear ? { day: 'numeric', month: 'short' } : { day: 'numeric', month: 'short', year: 'numeric' }, s)
}

export function zoneName(minutes) {
  const sign = minutes < 0 ? '-' : '+', m = Math.abs(minutes)
  return `UTC${sign}${Math.floor(m / 60)}${m % 60 ? ':' + String(m % 60).padStart(2, '0') : ''}`
}
