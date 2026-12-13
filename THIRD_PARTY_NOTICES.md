# Third-party research references

The current new source files in `src/`, `tools/`, and `tests/` are host-side scaffolding. Phase 15 independently implements selected protocol behavior: bounded, percent-encoded adapter datagrams reference `EntryNav2-CarPlay-Cluster`, and F54 handle-learning/layout semantics reference `nbtevo-carplay-advanced`. Phase 16 compiles the fixed-snapshot `reference/EntryNav2-CarPlay-Cluster/rgd/iap2_rgd.c` as the parser/component-builder dependency of `rgd_guidance_adapter`, `identify_rgd_builder`, and their host tests. Phase 17 independently implements explicit native-allocation, joinable-worker and per-call lease contracts after reviewing the same project's `rgd_shim.c`; it does not link or execute that shim. Phase 18 adds the native session registry and minimal candidate orchestration using the same attributed acquisition architecture and the separately attributed F54 HUDTerminal semantics; it remains a host model and neither links nor executes the upstream shim. No factory binary is linked into the host tests. Phase 19 adds the EntryEvo `libvmostclient`/`vmostd` transport after reviewing `EntryNav2-Android-Auto/platform/vmost_client.*`, and implements the F54 MOST controller, sink and HUDTerminal codec from the protocol behavior and MINI F54 evidence in `nbtevo-carplay-advanced`; it does not port the QNX DSI client or enable terminal `82/02`. The applicable Required Notices are retained below and in the corresponding implementation files. The following repositories are retained under `reference/` for analysis and explicitly attributed reuse.

## nbtevo-carplay-advanced

Source: https://github.com/st1ng/nbtevo-carplay-advanced

Required Notice: Copyright 2026 nbtevo-carplay-advanced contributors

Licensed under PolyForm Noncommercial License 1.0.0, except where an upstream file says otherwise. Its `NOTICE` also carries:

Required Notice: Copyright (c) 2026 nanaisu - NBT-AAD (https://github.com/Sq00ky/Supra-iDrive6-Android-Auto)

Mapbox-derived HUD glyphs retain their separate ISC notices. Consult the upstream `LICENSE` and `NOTICE` before copying any implementation.

## EntryNav2-Android-Auto

Source: https://github.com/Jiraiya43/EntryNav2-Android-Auto

Required Notice: Copyright (c) 2026 Jiraiya43 - EntryNav2 (EntryEvo) Android Auto

Licensed under PolyForm Noncommercial License 1.0.0. Consult upstream `LICENSE.md` and individual file headers before copying or adapting code.

## EntryNav2-CarPlay-Cluster

Source: https://github.com/nivanikov/EntryNav2-CarPlay-Cluster

Reviewed source snapshot: commit `ffee205de7e48e8f72d490932660980b35f077a2`.

Required Notice: Copyright (c) 2026 nivanikov - EntryNav2 CarPlay Cluster

Licensed under PolyForm Noncommercial License 1.0.0. Consult upstream `LICENSE.md` and individual file headers before copying or adapting code. The reviewed snapshot is a fixed-commit archive without `.git` metadata; no upstream deployment or persistence script has been approved or run.

Commercial use is outside these noncommercial grants unless separate permission is obtained.

---

# Added with the HUD screens (gear, rev band, drive mode, indicators, iDrive app)

## entryevo-entrynav2-carplay-HUD (the base of this repository)

Source: https://github.com/Stratosphere08/entryevo-entrynav2-carplay-HUD

This repository continues from its commit `64e3a56` with that history kept. Everything outside `hmiapp/` and
`install/` started as its code: the MOST HUDTerminal transport, the guidance forwarder, the probe and their tests.
Its README, kept as `UPSTREAM_README.md`, places it under the PolyForm Noncommercial License 1.0.0.

## EntryNav2-Android-Auto: the iDrive app framework in `hmiapp/`

Source: https://github.com/Jiraiya43/EntryNav2-Android-Auto

Required Notice: Copyright (c) 2026 Jiraiya43 - EntryNav2 (EntryEvo) Android Auto

`hmiapp/bmw_framework.*`, `guard_file.hpp`, `mono_clock.hpp`, `posted_task.hpp`, `vtable_check.hpp`, `app_log.*` and
the database format of `make_db.py` come from its `hmiapp/`, by way of entry-carplay. PolyForm Noncommercial
License 1.0.0; each file keeps its own header.

## entry-carplay

Source: https://github.com/deathwalker80/entry-carplay

Required Notice: Copyright (c) 2026 DeathWalkeR

`hmiapp/hud_app.cpp` follows the shape of its `hmiapp/cp_app.cpp`; `hmiapp/build.sh` and `hmiapp/make_db.py` are
adapted from its files of the same names. Those `hmiapp/` files carry PolyForm Noncommercial 1.0.0 headers; the rest of
entry-carplay is GPL-3.0 and none of it is used here.

## nbtevo-hud-sport

Source: https://github.com/ronpyvn/nbtevo-hud-sport

The idea of a rev band with the gear and the drive mode on the factory HUD comes from this project (NBT Evo). No
code of it is used here: its drawing path is specific to NBT Evo.
