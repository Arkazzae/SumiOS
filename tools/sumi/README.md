# sumi

The command line for the web portal. It pairs with a device on the home network and moves files to and from its card.

On the experimental [native USB Portal](../../targets/s3/net/README.md), open Settings → Portal → USB Portal and run `sumi pair 192.168.77.1`. The supported commands are `pair`, `status`, `ls`, `get`, `put` to a new name, and `logout`. Pair again each time you reopen the Portal. The other examples below require the full Portal.

It needs Python 3.9 or newer and nothing else. To have it on the path:

```sh
ln -s "$PWD/tools/sumi/sumi" ~/.local/bin/sumi
```

## Pairing

While the portal is on, the device's screen shows its address and a 6-digit code.

```sh
sumi pair 192.168.1.20      # or sumi.local; asks for the code
```

The token goes in `~/.config/sumi/devices.json`, readable only by you, and the device becomes the default. `-d <address>` or `SUMI_DEVICE` picks another one. `sumi logout` ends this computer's session; `sumi logout --all` ends every session on the device, browsers too.

## Files

```sh
sumi status
sumi ls /notes
sumi get /notes/Weekend.txt              # into the current folder; - writes to stdout
sumi put "Lista zakupów.txt" /notes/     # a path ending in / keeps the name
sumi mkdir /photos
sumi mv /notes/old.txt /notes/new.txt
sumi rm /photos                          # a file, or an empty folder
```

Card paths are absolute.

## Developer mode

Only a system with developer mode supports `push` and `log`. The native system does not have it yet. Releases up to 0.1.0-alpha.6 have it only in a build of their own, the standard one leaves it out. On such a build, turn it on in Settings first.

```sh
sumi push system.bin --log   # install, then follow the log
sumi push system.bin
sumi log             # until Ctrl-C; connects again when the device restarts
```

The device asks on its screen before it installs: Enter installs, Esc or 60 s without an answer cancels. It then restarts and keeps the new system only if it runs for 20 s.

## Exit codes

0 done, 1 the device said no, 2 a mistake in the command, 3 the device could not be reached.

## Tests

`make test-sumi` runs `test_sumi.py` against `tools/portal/mock.mjs`, so it needs Node 20 too.
