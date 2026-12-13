# Tutorial: from a cable to a working HUD

This walks through everything, in order, assuming you have never connected a computer to your car. Take it one step
at a time: every step says what you should see before you go on.

**Time:** about 30 minutes for the install, another 20 to tune it to your car.

**Read this first**

- This puts software on your car's head unit (the computer behind the iDrive screen). It has run in **one car**.
  It may behave differently in yours.
- Do every step **parked**. Calibration involves revving the engine and photographing the windscreen: do that
  stationary, in P or neutral, handbrake on, somewhere with fresh air.
- Nothing here changes the instrument cluster's coding and no factory file is replaced. Step 12 removes everything.
- Noncommercial use only. See the [licence](LICENSE.md).

## Contents

1. [What you need](#1-what-you-need)
2. [Get the files](#2-get-the-files)
3. [Connect the computer to the car](#3-connect-the-computer-to-the-car)
4. [Check that the head unit answers](#4-check-that-the-head-unit-answers)
5. [Check that your HUD can be drawn on](#5-check-that-your-hud-can-be-drawn-on)
6. [Install](#6-install)
7. [First look](#7-first-look)
8. [The HUD app in iDrive](#8-the-hud-app-in-idrive)
9. [Tune it to your car](#9-tune-it-to-your-car)
10. [Final check](#10-final-check)
11. [When something goes wrong](#11-when-something-goes-wrong)
12. [Remove it](#12-remove-it)

---

## 1. What you need

**The car**

- A BMW with the **EntryNav2** head unit (also called EntryEvo). This is the Linux-based unit, not NBT Evo.
- The **factory head-up display**, switched on in the car's settings.

You do not need to be sure about the head unit yet. Steps 4 and 5 test it without changing anything.

**Access to the head unit**

- **Root SSH enabled on the head unit**, and its **root password**. This is the one thing this tutorial cannot give
  you. A stock unit does not accept SSH logins. On the development car it was unlocked beforehand by a service that
  does this; coders who activate features on these units can usually do it. If you already run entry-carplay or
  EntryNav2 Android Auto, you have it.

**Hardware**

- An **ENET cable**: OBD plug on one end, network (RJ45) plug on the other. Sold as "BMW ENET cable".
- A computer with a network port. Most laptops need a **USB-to-Ethernet adapter**.

**Software on the computer**

- **macOS or Linux**: nothing to install. `ssh`, `scp` and `bash` are already there.
- **Windows**: the scripts here are not written for it. Use WSL (Windows Subsystem for Linux), which gives you a
  Linux terminal. This has not been tried.

**Optional**

- For **CarPlay turn arrows** on the HUD: [entry-carplay](https://github.com/deathwalker80/entry-carplay) with its
  HUD hook, installed and working. Gear, revs, drive mode and indicators do not need it.

## 2. Get the files

Open a terminal (macOS: the Terminal app) and run:

```sh
git clone https://github.com/zukica/entrynav2-hud-screens.git hud
cd hud/install
```

No git? Use the green **Code** button on the repository page, choose **Download ZIP**, unpack it, and `cd` into its
`install` folder.

Everything you need is in that `install` folder, already built. You do not need to compile anything.

**You should see** these files when you run `ls`:

```
EntryHud.manifest        MD5SUMS               install_hud.sh       send.sh
EntryHud.xml             MD5SUMS.hudapp        install_hud_app.sh   uninstall_hud.sh
EntryHud_ALL_Images.zip  entry-hud.service     libEntryHud.so
EntryHud_ALL_Texts.zip   entryevo-guidance-forwarder   f54-most-probe   ruler.sh
```

The only one you run yourself is **`send.sh`**. It finds the car, copies the folder to the head unit and runs one of
the other scripts there.

## 3. Connect the computer to the car

1. Park. Switch the **ignition on** (start button without the brake, or start the engine). The iDrive screen must be
   on and stay on. A long session with the engine off drains the battery; if you plan to take your time, run the
   engine or connect a charger.
2. Plug the ENET cable into the **OBD socket**: driver's footwell, above the pedals, usually behind a small flap.
3. Plug the other end into your computer (through the adapter if you use one).
4. Wait about 30 seconds.

There is nothing to configure. The car and the computer each pick an address starting with `169.254.` by themselves.
The head unit's is `169.254.1.0`.

**You should see** an address starting with `169.254.` on your computer:

```sh
ifconfig | grep "inet 169.254"        # macOS
ip -4 addr | grep 169.254             # Linux
```

No line? Unplug and replug the cable, check the ignition is on, wait again. On macOS, System Settings > Network
should list the adapter as "self-assigned IP".

> You may see **two** such lines, for example when Wi-Fi is on or an iPhone is plugged into the computer. That is
> fine: `send.sh` tries each and uses the one the car answers on.

## 4. Check that the head unit answers

```sh
bash send.sh check
```

It asks for the head unit's root password. Type it and press Enter; nothing appears while you type.

The first time, ssh may ask `Are you sure you want to continue connecting (yes/no)?`. Type `yes`.

**You should see** something like:

```
Cable address 169.254.253.12 -> root@169.254.1.0
== Log in (type the head unit's root password)
connected to: xse-j6-apn-entryevo
Linux 3.12.25-FR21.0 armv7l
/opt/hmi/data/ro/Plugins
/var/run/vmost_sockstream
```

What it tells you:

- `connected to:` you are in. The name contains `entryevo` on an EntryNav2 unit.
- `/opt/hmi/data/ro/Plugins` exists: the iDrive app can be installed.
- `/var/run/vmost_sockstream` exists: the unit talks MOST, which is how the HUD is reached.

If either of the last two lines says `No such file or directory`, stop here: this is a different head unit.

This step changed nothing on the car.

## 5. Check that your HUD can be drawn on

```sh
bash send.sh ruler.sh surfaces
```

This asks the instrument cluster which drawing areas it offers the head unit. It draws nothing.

**You should see** a list of sizes, like:

```
HUD 82/00 @ 0x0101. ImageGetSize for handles 1..40:
  handle  5: op=12 data=... => 126 x 77
  handle  6: op=12 data=... => 126 x 77
  ...
Picture surfaces: 23
```

and at the end `HUD cleared; entry-hud.service: ...`.

- **Lines ending in a size, including a pair around `126 x 77`:** your HUD works the same way. Go on.
- **Only `no answer` lines, `Picture surfaces: 0`, or an error:** your HUD is not reachable this way. Do not install.

## 6. Install

```sh
bash send.sh install_hud_app.sh
```

This takes about a minute and then **reboots the head unit**: the iDrive screen goes dark and comes back with the
BMW logo. That is expected. iDrive only loads new apps when it starts.

**You should see**, in this order:

```
== Upload
== Run install_hud_app.sh  on the unit
EntryHud.xml: OK
...
== forwarder
/ read-only again
ExecStart=/opt/entry-carplay/entryevo-guidance-forwarder --gear --revs=6000,5000,5600 --mode --turn --visible=117,73
entry-hud.service: active
...
gear screen: P
forwarder step done
== app
...
installed; rebooting the head unit in 5 s
```

Then the connection drops. That is the reboot, not an error.

The lines that matter:

| Line | Meaning |
|---|---|
| `entry-hud.service: active` | The HUD program is running. |
| `gear screen: P` | It read the gear from the car and drew it. |
| `installed; rebooting...` | The iDrive app is in place. |

A line `mount: / is busy` can appear when you install over an older version. It is harmless.

If it stops with a message instead, nothing half-installed is left running: see [step 11](#11-when-something-goes-wrong).

Wait about two minutes for the head unit to come back.

## 7. First look

Look at the head-up display, with no navigation route active.

**You should see**, to the right of the speed:

- the **gear**: `P` while parked;
- a row of small **grey cells** above it: the rev band. It may only appear once the engine runs.

Now try, still parked:

- **Start the engine.** The band shows and its first cells turn white.
- **Switch on an indicator.** An amber arrow blinks beside the gear, on the matching side.
- **Switch the drive mode to SPORT.** The word may appear above the band. If it does not, your car uses different
  numbers: step 9 sorts that out.

Nothing on the HUD at all? Check that the head-up display is switched on in the car's settings, then see step 11.

## 8. The HUD app in iDrive

Open the **Media** menu in iDrive and scroll: there is a new row called **HUD**.

Inside are five switches:

| Switch | What it controls |
|---|---|
| Gear | The gear letter or number. |
| Rev counter | The band of cells. |
| Drive mode | The mode word above the band. |
| Turn indicators | The blinking arrows. |
| CarPlay turn arrows | Turn-by-turn arrows from a phone route (needs entry-carplay). |

A change shows on the HUD within a second. The switches are remembered across restarts.

Switch everything off and the HUD looks exactly as it did before you installed.

## 9. Tune it to your car

The install uses the development car's numbers. Four things may need changing. You change them by running
`install_hud.sh` with your own options. This does **not** reboot; the HUD updates in a few seconds.

> **Important:** the options you pass replace all the old ones. Always give the full set, even the ones you are not
> changing. Leaving `--turn` out switches the indicator arrows off.

The full set, as installed:

```sh
bash send.sh install_hud.sh --gear --revs=6000,5000,5600 --mode --turn --visible=117,73
```

### 9.1 Rev band: `--revs=MAX,WARN,SHIFT`

Three engine speeds, in rpm:

| Number | Meaning | How to choose |
|---|---|---|
| MAX | The band is completely full. | Where your rev counter's red zone starts. |
| WARN | Cells from here up are amber. | About 1000 below MAX. |
| SHIFT | Everything, gear included, turns amber. | About 400 below MAX. |

A diesel with its red zone at 5000 might use `--revs=5000,4000,4600`.

This HUD cannot show red, so amber is the warning colour.

### 9.2 Drive mode: `--mode`

The car reports the drive mode as a number. On the development car, 3 is COMFORT and 4 is SPORT. With plain `--mode`
the names are: 4 = SPORT, 5 = SPORT+, 7 = ECO PRO. Any other number shows nothing, which is why COMFORT is silent.

To find your car's numbers:

1. Put the car in one mode, wait two seconds, then the next mode, and so on. Note the order.
2. Run:
   ```sh
   bash send.sh log
   ```
3. Look for lines `drive mode value: N`, in the order you switched.

If your numbers match, keep `--mode`. If not, name them yourself:

```sh
--mode=2:SPORT,6:ECO
```

Rules for names: no spaces, and only the letters `S P O R T E C` and `+`, because the word is drawn from shapes and
only those are defined. `SPORT`, `SPORT+`, `ECO` and `ECOPRO` all work.

### 9.3 Indicators: `--turn=LEFT,RIGHT,BOTH`

The default is `1,2,3`. Test: indicate left, indicate right, press the hazard button.

- Arrows on the correct sides, both for hazards: keep `--turn`.
- Wrong side or nothing: run `bash send.sh log`, find the lines `indicator value: N` for left, right and hazards,
  and pass them in that order, for example `--turn=2,1,3`.

### 9.4 Visible window: `--visible=W,H`

The cluster says the picture is 126 x 77 pixels, but the windscreen shows a little less, and how much depends on the
car. If the last rev cell or the bottom of the gear digit looks cut off, measure it:

1. Sit in your normal driving position, phone ready.
2. Run:
   ```sh
   bash send.sh ruler.sh
   ```
3. A grid appears on the HUD for 30 seconds. **Photograph it**, holding the phone steady at eye height.
4. The normal HUD comes back by itself.

Reading the photo:

- There is a line every **10 pixels**, across and down.
- The **amber** vertical lines are at 50 and 100. The amber horizontal line is at 50.
- Count the vertical lines from the left edge. If you see lines up to 110 and a bit of space after, your width is
  about 117. If you see the 120 line too, it is about 123.
- Count the horizontal lines from the top the same way for the height.
- If you can see an amber line right on the right or bottom edge, nothing is cut off there: use 126 or 77.

Then install with your numbers, for example `--visible=120,75`. When unsure, choose a few pixels smaller: everything
then fits, with a slightly bigger margin.

### 9.5 Apply

Put your four choices together and send them. Example:

```sh
bash send.sh install_hud.sh --gear --revs=5000,4000,4600 --mode=2:SPORT,6:ECO --turn --visible=120,75
```

**You should see** your options on the `ExecStart=` line, then `entry-hud.service: active` and `installed`.

To make your numbers the default for later reinstalls, edit the `ExecStart=` line in `entry-hud.service` and update
its line in `MD5SUMS` (`md5sum entry-hud.service`, or `md5 -r` on macOS).

## 10. Final check

Parked, engine running:

- [ ] Gear shows `P`; `R`, `N`, `D` when you select them (foot on the brake).
- [ ] The band fills as you raise the revs, turns amber at your WARN speed, and everything goes amber at SHIFT.
- [ ] All cells along the top are complete; the gear digit is not cut at the bottom.
- [ ] SPORT (and ECO PRO, if you have it) show their word; COMFORT shows none.
- [ ] Left, right and hazards blink on the correct sides.
- [ ] Each of the five iDrive switches hides and shows its part.
- [ ] With entry-carplay: start a route on the phone. The arrow replaces the gear screen, and the gear screen
      returns when the route ends.

On the road, with a passenger watching if you can: the gear numbers 1 to 8 follow the gearbox in manual or sport
mode.

Unplug the ENET cable when you are done. The HUD does not need it.

## 11. When something goes wrong

**`The head unit ... does not answer`**
The cable or the ignition. Check step 3. If your computer has a `169.254.` address and it still fails, SSH is not
enabled on the head unit (see step 1).

**`Permission denied`**
Wrong password, or root login is not enabled.

**`no matching host key type` or `no matching key exchange method` when using plain `ssh`**
The unit's SSH server is old. Use `send.sh`, which adds the options it needs. By hand they are:
`-oHostKeyAlgorithms=+ssh-rsa -oKexAlgorithms=+diffie-hellman-group14-sha1`, and `scp` needs `-O`.

**`upload damaged: nothing installed`**
A file did not arrive whole. Run the same command again.

**`LIBRARY CHECK FAILED - nothing changed`**
The iDrive app does not fit this unit's software version. Nothing was installed. You can still have the HUD screens
without the app: `bash send.sh install_hud.sh`.

**`entry-hud.service is not active: app NOT installed`** or the HUD stays empty
Run `bash send.sh log` and read the last lines.
- `HUDTerminal ready` followed by `gear screen: P`: the program works; check the HUD is switched on in the car and
  the Gear switch in the iDrive app is on.
- No `ready` line: the cluster does not answer. Your HUD may be connected differently.

**The HUD row is missing from the Media menu**
The unit must reboot after the install. If it did and the row is still missing, look at the app's own log:
`ssh` in and read `/var/local/data/EntryHud/app.log`.

**iDrive misbehaves after the install**
Stop the app from loading without removing anything. Log in and run
`touch /var/local/data/EntryHud/app.disable`, then reboot the unit with `systemctl --force reboot`. The HUD screens
keep working; only the menu row is gone. Delete that file to bring the app back.

**The gear shows a wrong letter or number**
The gearbox values were confirmed for P, R, N and D on an automatic. Please open an issue with what the HUD shows
against the real gear.

**The HUD went blank for half a minute**
After three pictures in a row that the cluster refuses, the program pauses for 30 seconds and tries again. If it
keeps happening, send the log.

**Getting the previous version back after an update**
The installer keeps the program it replaced as `/opt/entry-carplay/entryevo-guidance-forwarder.prev`.

## 12. Remove it

```sh
bash send.sh uninstall_hud.sh
```

This removes the program, its service, the iDrive app and its settings, takes its line out of the reset blacklist,
and reboots the head unit. If you use entry-carplay, it stays, but its turn arrows no longer reach the HUD: they are
drawn by this program.

To remove only the iDrive app and keep the screens:

```sh
bash send.sh install_hud_app.sh remove
```
