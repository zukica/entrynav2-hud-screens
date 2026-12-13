# EntryNav2 HUD screens

![The HUD screens: speed from the car, then drive mode, rev band, gear and a blinking indicator arrow](docs/banner.png)

[![Ko-fi](https://img.shields.io/badge/Ko--fi-buy%20me%20a%20coffee-ff5e5b?logo=ko-fi&logoColor=white)](https://ko-fi.com/zukica)
[![GitHub Sponsors](https://img.shields.io/badge/GitHub-sponsor-ea4aaa?logo=githubsponsors&logoColor=white)](https://github.com/sponsors/zukica)

Gear, a rev band, the drive mode and the turn indicators on the factory head-up display of a BMW with the
**EntryNav2** head unit, plus an iDrive app to switch each of them on and off. CarPlay turn-by-turn arrows on the HUD
keep working alongside.

Everything is drawn by the head unit over MOST, into the area the instrument cluster lends to navigation. Nothing in
the cluster is coded or flashed, and no factory file on the head unit is replaced.

*The picture is an illustration drawn from the real layout code (`tools/banner.py`), not a photo. The speed is the
car's own; everything right of it is this project.*

> **Status: a hobby project, running in one car.** Every number below was measured on that car. Yours may differ:
> see [Calibration](#calibration). Noncommercial use only, see [Licence](#licence).

## What you get

```
          SPORT                 drive mode (COMFORT shows nothing)
   ▄ ▄ ▄ ▄ ▄ ▄ ▄ ▄ ▄            rev band: white, amber near the redline
  ▄
 ▄      ◀   4   ▶               gear (P R N D 1-9), blinking amber arrows with the indicators
▄
```

- **Gear**: P, R, N, D or the gear number, in a slanted rounded digit.
- **Rev band**: 12 cells, white up to a warning speed, amber above it. Past the shift speed the whole band and the
  gear turn amber. This HUD has no red.
- **Drive mode**: the word above the band. A mode you do not name is not shown.
- **Turn indicators**: amber arrows beside the gear, blinking while the indicator is on.
- **CarPlay turn arrows**: a route on the HUD takes the area over; the screens come back when it ends. Factory
  navigation takes priority the same way.
- **iDrive app "HUD"** in the Media menu: one switch each for Gear, Rev counter, Drive mode, Turn indicators and
  CarPlay turn arrows. They apply within a second, no restart.

## What you need

- A BMW with the EntryNav2 head unit (Linux, Jacinto 6) and the factory HUD, with the HUD on MOST as FBlock `0x82`.
- Root SSH to the head unit over ENET (`169.254.1.0` on this car).
- For CarPlay arrows only: [entry-carplay](https://github.com/deathwalker80/entry-carplay) with its HUD hook, which
  sends the phone's route guidance to `127.0.0.1:42043`. The gear, rev, mode and indicator screens need none of it.

## Install

**New to this? Follow the [step-by-step tutorial](TUTORIAL.md):** cable, connection check, install, the iDrive app,
tuning to your car, troubleshooting and removal.

The short version, car parked, ENET cable in, ignition on:

```sh
cd install
bash send.sh check                  # can I reach the head unit? changes nothing
bash send.sh install_hud_app.sh     # screens + iDrive app; reboots the head unit
```

`send.sh` runs on your computer (macOS or Linux): it finds the cable's address, copies the folder to the unit with
the options its old SSH server needs, and runs the script you name there.

| Script | What it does |
|---|---|
| `install_hud_app.sh` | Forwarder, service and the iDrive app. Reboots the unit (iDrive reads plugins at start). |
| `install_hud.sh` | Forwarder and service only, no reboot. Arguments replace the options in `entry-hud.service`. |
| `install_hud_app.sh remove` | Removes the iDrive app only. |
| `uninstall_hud.sh` | Removes everything this repository installs. Reboots. |
| `ruler.sh` | Calibration grid, see below. |
| `send.sh log` | The forwarder's last log lines. |

It installs `/opt/entry-carplay/entryevo-guidance-forwarder`, `/etc/systemd/system/entry-hud.service`, the plugin in
`/opt/hmi/data/ro/Plugins/EntryHud`, switch files in `/var/local/data/EntryHud`, and one line in
`/usr/local/etc/RSTM_BlackList.conf` so that a failing service does not restart the head unit.

**Not yet tried:** a first install on a unit that has never had entry-carplay. On the development car these scripts
have only run as updates. Read the output the first time; `uninstall_hud.sh` undoes it.

## Calibration

The options live in `install/entry-hud.service`; pass your own to `install_hud.sh` to change them.

| Option | Meaning | Measured on this car |
|---|---|---|
| `--gear` | Show the gear when no route is on the HUD. | P, R, N, D confirmed |
| `--revs=MAX,WARN,SHIFT` | Band full at MAX rpm, amber from WARN, all amber from SHIFT. | `6000,5000,5600` |
| `--mode=N:NAME,...` | Name the drive-mode numbers to show. Default: 4 SPORT, 5 SPORT+, 7 ECO PRO. | 3 = COMFORT, 4 = SPORT confirmed; 5 and 7 not |
| `--turn=L,R,B` | Indicator values for left, right, both. Default `1,2,3`. | confirmed |
| `--visible=W,H` | The part of the 126 x 77 picture the windscreen really shows. | `117,73` |

- **Finding your numbers**: `/tmp/entryevo-guidance-forwarder.log` on the unit prints `drive mode value: n` and
  `indicator value: n` as they change.
- **Finding your visible window**: `bash send.sh ruler.sh` draws a grid for 30 seconds, a line every 10 pixels with
  amber lines at 50 and 100. Photograph it from the driving position and count the lines.
- The mode word is drawn from polygons, with the letters `S P O R T E C +` only.

## What the HUD allows

Measured, so you do not have to:

- **Colours**: white, grey and amber. No red, green or blue.
- **Speed**: about four pictures a second, however small the change.
- **Area**: the cluster reports 23 drawing surfaces, up to 250 x 116. With its navigation layout only one spot shows
  on the glass: the 126 x 77 picture right of the speed, of which about 117 x 73 is visible. The speed itself cannot
  be drawn over.
- The cluster's phone and media lists use a second, wider layout (two text lines of 184 x 17). How the head unit
  switches it on is not known yet.
- **MOST**: HUDTerminal `0x82/00`; vehicle data is polled from FBlock `0x05/00`: gear `0x228`, engine speed `0xCD0`
  (rpm x 4), drive mode `0xC73`, indicators `0xCCA`.

## Build

Host tests need a C++11 compiler and Python 3:

```sh
make reference      # fetches the third-party iAP2 parser at a pinned commit
make hud-test       # unit tests, a 1000-seed fuzz of the MOST conversation, the probe against a fake HUD
```

The head unit's programs are cross-built with [zig](https://ziglang.org) 0.17 (target `arm-linux-gnueabihf`, glibc 2.15):

```sh
make ZIG=zig build/target/entryevo-guidance-forwarder build/target/f54-most-probe
```

The iDrive plugin needs GCC 4.6/4.7 for `arm-linux-gnueabihf` and link stubs of the HMI's two framework libraries,
as in the toolchain of [EntryNav2-Android-Auto](https://github.com/Jiraiya43/EntryNav2-Android-Auto):

```sh
cd hmiapp && sh build.sh <sdk> ../build/hmiapp && python3 make_db.py res ../build/hmiapp
```

No BMW file is part of this repository, and none is needed to run the tests.

## Layout

| Path | |
|---|---|
| `src/f54_most*.{h,cpp}` | Drawing calls, the screen layout, and the controller that shares the HUD with guidance. |
| `src/entryevo_guidance_forwarder.cpp` | The program on the unit: options, switches, CarPlay guidance input. |
| `src/f54_most_probe.cpp` | Measuring tool: surfaces, test cards, the ruler grid. |
| `tests/gear_screen_test.cpp`, `tests/gear_fuzz.cpp` | The screens against a fake car; the fuzz. |
| `hmiapp/` | The iDrive app. |
| `install/` | Ready-built files and the scripts that install them. |
| `dist/`, `UPSTREAM_README.md` | The upstream project's own package and README, unchanged. |

## Safety

Install and calibrate parked. A HUD is in your line of sight: keep what it shows quiet. The forwarder stops drawing
and waits 30 seconds if the cluster refuses three pictures in a row, and steps aside whenever the car's own
navigation uses the HUD.

## Credits

This repository continues [Stratosphere08/entryevo-entrynav2-carplay-HUD](https://github.com/Stratosphere08/entryevo-entrynav2-carplay-HUD),
which found how to draw on the HUD over MOST from EntryNav2, with its history kept. The iDrive app stands on
[Jiraiya43](https://github.com/Jiraiya43/EntryNav2-Android-Auto)'s app framework by way of
[entry-carplay](https://github.com/deathwalker80/entry-carplay). The idea of a sport HUD comes from
[nbtevo-hud-sport](https://github.com/ronpyvn/nbtevo-hud-sport). Details and required notices:
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Support

If this made your HUD more useful, you can [buy me a coffee on Ko-fi](https://ko-fi.com/zukica) or
[sponsor me on GitHub](https://github.com/sponsors/zukica). The projects under [Credits](#credits) did the
groundwork; consider supporting them too.

## Licence

[PolyForm Noncommercial 1.0.0](LICENSE.md), like the projects it builds on. Personal, research and hobby use is
welcome. Selling it, or installing it for money, is not allowed.

Not affiliated with or endorsed by BMW. Use at your own risk.
