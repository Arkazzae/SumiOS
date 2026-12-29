# Wi-Fi Toolkit

A drawer of network tools for the Cardputer: the Wi-Fi around you, its signal
over time, a ping, a port check, wake-on-LAN, and a look at who is on your own
network. The drawer starts no requests; each tool asks only its own.

| Drawer | Wi-Fi | Signal monitor |
| --- | --- | --- |
| ![The five tools](pictures/drawer.png) | ![Channels around you](pictures/networks.png) | ![The signal over time](pictures/monitor.png) |

Arrows move through the five tools, Enter opens one, Esc goes back.

- **Wi-Fi** charts the strongest signal reported on each channel from 1 to 14,
  and names the clearest. Left and right read a network; Space searches again.
  **Tab** opens the **signal monitor**, a live graph of your own level, one
  sample a second. A red band marks a drop, counted once; Backspace clears the
  graph, Esc returns to the channels. Old firmware without the signal action
  falls back to the whole snapshot, which may wait for a reconnect.
- **Ping** takes an address, a number inside your own network, or a name. A name
  shows the address it resolves to while you type; Enter times four echoes to it
  and gives the average and the loss. A kept address shows its name, found by a
  reverse lookup. Esc stops.
- **Ports** checks the eight usual ports of an address, or a range you type after
  a colon, up to 32 at once: `nas:8000-8007`, or `:443` for one. Each is open,
  closed or silent.
- **Wake** sends one magic packet to a kept computer by its MAC address.
- **My network** shows your address, mask, gateway, DNS and signal.

The picker keeps the addresses you ping or scan, newest last, and a name you
give one stays with it. Ctrl + Backspace clears the field.

## Who is on the network

In the Ping or Ports picker, **Tab** sweeps your own subnet — a /24 or narrower
— one host at a time and lists every one that answers, with its address and MAC.
Esc stops the sweep where it is. A **trace** (from the service) names each hop to
a host by its growing TTL. Both walk only inside your own network.

## Build and test

On the device the service needs a package recognised as official. The standalone
build is for development.

```sh
make build/host/app_toolkit && build/host/app_toolkit
python3 tools/apps/build.py --out build/toolkit apps/toolkit
```

The screenshots and app tests use local fixtures in three languages. The service
tests use simulated peers. No traffic goes to your network.

## Obsługa

Strzałki wybierają jedno z pięciu narzędzi, Enter otwiera, Esc wraca.

- **Wi-Fi** pokazuje najsilniejszy sygnał na każdym kanale i wskazuje
  najczystszy. Spacja ponawia skan, a **Tab** otwiera **monitor sygnału** —
  wykres własnego poziomu, próbka co sekundę. Czerwony pasek to przerwa, liczona
  raz; Backspace czyści wykres.
- **Ping** przyjmuje adres, numer w Twojej sieci lub nazwę. Nazwa pokazuje adres,
  na który wskazuje; Enter mierzy cztery echa, średnią i straty.
- **Porty** sprawdzają osiem typowych portów albo zakres po dwukropku, do 32:
  `nas:8000-8007`. Każdy jest otwarty, zamknięty lub cichy.
- **Rozbudź** wysyła pakiet magiczny do komputera po adresie MAC.
- W pickerze **Tab** przeszukuje Twoją podsieć i wypisuje hosty, które
  odpowiadają. Esc przerywa. Trasa nazywa kolejne skoki do hosta.

## Русский

Стрелки выбирают один из пяти инструментов, Enter открывает, Esc назад.

- **Wi-Fi** показывает сильнейший сигнал на каждом канале и самый свободный.
  Пробел повторяет поиск, а **Tab** открывает **монитор сигнала** — график
  своего уровня, замер раз в секунду. Красная полоса — обрыв, считается один
  раз; Backspace очищает график.
- **Пинг** принимает адрес, номер в вашей сети или имя. Имя показывает адрес, на
  который указывает; Enter измеряет четыре эха, среднее и потери.
- **Порты** проверяют восемь обычных портов или диапазон после двоеточия, до 32.
- **Будить** шлёт магический пакет компьютеру по MAC-адресу.
- В пикере **Tab** обходит вашу подсеть и перечисляет ответившие хосты.
