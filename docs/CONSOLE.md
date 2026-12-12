# Remote console

Add `rc` to the `dtoverlay=emu68,...` line in config.txt (`dtoverlay=emu68,rc,ethernet,...`), or pass `--console` to the card builder. The firmware reports its console address as `[RC] remote control at ...`. Use the address assigned to your device; no fixed address is shipped. The service uses UDP 6868 and is unauthenticated. Enable it only on a trusted network.

The client requires Python 3 and a system `nc` command (netcat). Its current pipe/select transport is intended for macOS/Linux; Windows users can run it under WSL. This limitation does not apply to the cross-platform card-image builder.

```sh
python3 tools/amipi603-console.py HOST ping
python3 tools/amipi603-console.py HOST log -f
python3 tools/amipi603-console.py HOST state 5
python3 tools/amipi603-console.py HOST board 5
python3 tools/amipi603-console.py HOST temp
python3 tools/amipi603-console.py HOST v3d 9
python3 tools/amipi603-console.py HOST paula-hdmi state
python3 tools/amipi603-console.py HOST paula-hdmi on
python3 tools/amipi603-console.py HOST paula-hdmi off
```

Replace HOST with the reported address. `v3d 10/11` disables/enables the optional direct render path. `hdmi-tone on|off|state|takeover` controls the diagnostic tone when compiled in. Paula also accepts `stats-reset` and `mode full|silent|observer-only`. Enabling Paula takes an initial 2 MiB Chip RAM snapshot. These operations affect the running device; missing acknowledgements are not proof that an operation did not happen.

`mem` reads Amiga memory; `vmem` reads PPC effective memory. `mouse`, `watch`, `bus`, `pc` and `ppc` support diagnosis. Start with state and logs. Memory dumps may contain private data and are not release artifacts. Diagnostics and the optional built-in DHCP path are limited; the console is not a general network stack or a persistent remote management service.
