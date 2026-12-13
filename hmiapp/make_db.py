#!/usr/bin/env python3
# Copyright (c) 2026 DeathWalkeR
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The HUD plugin's text and image databases, in the format of Jiraiya43's hmiapp/make_db.py (EntryNav2 Android
Auto): EntryHud_ALL_Texts.zip holds <lang>.txt ("id=text" lines, UTF-8), EntryHud_ALL_Images.zip holds
<imageId>.png; members deflated, fixed date: the same input gives the same bytes.

Usage: make_db.py <res dir> <output dir>
"""
import sys
import zipfile
from pathlib import Path

FIXED_DATE = (2026, 12, 10, 0, 0, 0)
LANGS = {  # code and name (line 100000, as in Jiraiya43's databases)
    "de": "Deutsch", "en-UK": "English (UK)", "en-US": "English (US)", "es-ES": "Español", "es-US": "Español (US)",
    "fr-FR": "Français", "fr-CA": "Français (CA)", "it": "Italiano", "pt": "Português", "ru": "Russian", "pl": "Polski",
}
TEXTS = {
    1: "HUD",
    10: "Gear",
    11: "Rev counter",
    12: "Drive mode",
    13: "CarPlay turn arrows",
    14: "Turn indicators",
}
LANG_TEXTS = {}


def add(archive, name, data):
    info = zipfile.ZipInfo(name, FIXED_DATE)
    info.compress_type = zipfile.ZIP_DEFLATED
    archive.writestr(info, data)


def main():
    res, out = Path(sys.argv[1]), Path(sys.argv[2])
    out.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(out / "EntryHud_ALL_Texts.zip", "w") as z:
        for lang, name in LANGS.items():
            texts = dict(TEXTS)
            texts.update(LANG_TEXTS.get(lang, {}))
            body = "100000=%s\n" % name + "".join("%d=%s\n" % (k, texts[k]) for k in sorted(texts))
            add(z, lang + ".txt", body.encode("utf-8"))
    with zipfile.ZipFile(out / "EntryHud_ALL_Images.zip", "w") as z:
        add(z, "55011.png", (res / "hud_row_icon_63x54.png").read_bytes())
        add(z, "55012.png", (res / "hud_preview_549x484.png").read_bytes())
    print("wrote EntryHud_ALL_Texts.zip, EntryHud_ALL_Images.zip in", out)


if __name__ == "__main__":
    main()
