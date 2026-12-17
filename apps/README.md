# Official apps

Each app has its own folder: `app.c`, a test and the approved pictures. They use [`sumios.h`](../sdk/include/sumios.h) and nothing else, like everyone's apps. [Writing an app](../docs/apps.md#writing-an-app) explains how that works.

They run in tests on a computer. `python tools/apps/build.py --flash <port>` builds them into packages and installs all of them on the device, replacing the apps that were there.

| App | |
| --- | --- |
| [`calculator`](calculator) | A calculator that works like a paper tape |
| [`clock`](clock) | The time in other cities, a timer and a stopwatch |
| [`files`](files) | What is on the microSD card, and what fills it |
| [`level`](level) | A spirit level, on an edge or lying down |
| [`notes`](notes) | Notes and lists to tick off, saved as plain text files |
| [`snake`](snake) | The classic, with a snake that glides |
