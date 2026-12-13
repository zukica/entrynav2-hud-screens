#!/bin/sh
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# ON the head unit: install the iDrive app "HUD" (../hmiapp: libEntryHud.so, a row in the Media menu with a switch
# for each HUD screen) and the forwarder that reads its switches (install_hud.sh). Upload this whole folder first.
# REBOOTS the unit at the end: iDrive reads its plugins only at start.
# Remove the app again:  sh install_hud_app.sh remove     Keep it from loading: touch /var/local/data/EntryHud/app.disable
set -u
S=$(cd "$(dirname "$0")" && pwd)
cd "$S" || exit 1
RO=0
rw() { grep -q ' / [^ ]* ro[, ]' /proc/mounts || return 0; mount -o remount,rw / && RO=1; }
ro() { sync; [ $RO = 1 ] && mount -o remount,ro / && echo "/ read-only again"; }
if [ "${1:-}" = remove ]; then
    rw || { echo "/ not writable: nothing changed"; exit 1; }
    rm -rf /opt/hmi/data/ro/Plugins/EntryHud
    ro
    rm -rf /var/local/data/EntryHud     # no switch files = every HUD screen on
    echo "removed; rebooting the head unit in 5 s"
    sleep 5
    systemctl --force reboot
    exit 0
fi
md5sum -c MD5SUMS.hudapp || { echo "upload damaged: nothing installed"; exit 1; }
MISSING=$(LD_TRACE_LOADED_OBJECTS=1 LD_WARN=yes LD_BIND_NOW=yes LD_LIBRARY_PATH=/usr/local/lib:/opt/hmi/lib:/usr/lib:/lib \
    /lib/ld-linux-armhf.so.3 ./libEntryHud.so 2>&1 | grep -E 'not found|undefined symbol' || true)
[ -z "$MISSING" ] || { echo "LIBRARY CHECK FAILED - nothing changed:"; echo "$MISSING"; exit 1; }
[ -d /opt/hmi/data/ro/Plugins ] || { echo "no /opt/hmi/data/ro/Plugins here: nothing installed"; exit 1; }
echo "== forwarder"
sh "$S/install_hud.sh" | sed 's/^installed$/forwarder step done/'
[ "$(systemctl is-active entry-hud.service)" = active ] || { echo "entry-hud.service is not active: app NOT installed"; exit 1; }
echo "== app"
ls /opt/hmi/data/ro/Plugins
rw || { echo "/ not writable: app not installed"; exit 1; }
mkdir -p /opt/hmi/data/ro/Plugins/EntryHud &&
    for f in EntryHud.xml EntryHud.manifest EntryHud_ALL_Images.zip EntryHud_ALL_Texts.zip libEntryHud.so; do
        # a new file moved into place: iDrive keeps the old one it has open until the reboot
        cp -f $f /opt/hmi/data/ro/Plugins/EntryHud/$f.new && mv -f /opt/hmi/data/ro/Plugins/EntryHud/$f.new /opt/hmi/data/ro/Plugins/EntryHud/$f || exit 1
    done &&
    chmod 755 /opt/hmi/data/ro/Plugins/EntryHud/libEntryHud.so || { ro; echo "COPY FAILED: run with 'remove'"; exit 1; }
ro
mkdir -p /var/local/data/EntryHud && touch /var/local/data/EntryHud/maintenance    # the app keeps a log there: app.log
md5sum /opt/hmi/data/ro/Plugins/EntryHud/*
echo "installed; rebooting the head unit in 5 s"
sleep 5
systemctl --force reboot
