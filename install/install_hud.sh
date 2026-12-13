#!/bin/sh
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# ON the head unit: install or update the HUD forwarder and entry-hud.service. Upload this whole folder first.
# No factory file is replaced; / is writable only while copying. Undo: uninstall_hud.sh.
# A forwarder it replaces is kept as /opt/entry-carplay/entryevo-guidance-forwarder.prev.
#   sh install_hud.sh                       the options in entry-hud.service
#   sh install_hud.sh --gear --revs=5000,4300 --mode=2:MID,7:GREEN     your own (no spaces inside a name)
#   sh install_hud.sh nogear                no screens at all, CarPlay turn arrows only
# ponytail: the first install on a unit without entry-carplay (the mkdir / enable / blacklist lines) is the same
# as entry-carplay's installer does it, but has only ever run as an update here. Check the output the first time.
set -u
S=$(cd "$(dirname "$0")" && pwd)
D=/opt/entry-carplay
H=/etc/systemd/system/entry-hud.service
HW=/etc/systemd/system/multi-user.target.wants/entry-hud.service
B=/usr/local/etc/RSTM_BlackList.conf
V=/var/local/data/EntryHud
cd "$S" || exit 1
md5sum -c MD5SUMS || { echo "upload damaged: nothing installed"; exit 1; }
# Arguments = the forwarder's options instead of the ones in entry-hud.service ("nogear" = none at all).
if [ $# -gt 0 ]; then
    o=" $*"; [ "$1" = nogear ] && o=""
    case "$o" in *[!A-Za-z0-9\ =:,+_-]*) echo "odd characters in the options: nothing installed"; exit 1;; esac
    sed "s|^\(ExecStart=[^ ]*\).*|\1$o|" entry-hud.service > /tmp/entry-hud.service.opts
else
    cp entry-hud.service /tmp/entry-hud.service.opts
fi
systemctl stop entry-hud.service 2>/dev/null
ro=0
grep -q ' / [^ ]* ro[, ]' /proc/mounts && ro=1
[ $ro = 1 ] && { mount -o remount,rw / || { echo "/ not writable: nothing installed"; systemctl start entry-hud.service; exit 1; }; }
ok=1
mkdir -p $D /etc/systemd/system/multi-user.target.wants $V || ok=0
if [ -f $D/entryevo-guidance-forwarder ]; then
    cmp -s entryevo-guidance-forwarder $D/entryevo-guidance-forwarder || cp -pf $D/entryevo-guidance-forwarder $D/entryevo-guidance-forwarder.prev
fi
cp -f entryevo-guidance-forwarder $D/ && chmod 755 $D/entryevo-guidance-forwarder || ok=0
cp -f /tmp/entry-hud.service.opts $H && chmod 644 $H || ok=0
ln -sf $H $HW || ok=0
# ResetManager restarts the head unit when a service fails, unless the service is listed as name/0/0.
if [ -f $B ] && ! grep -q '^entry-hud.service/' $B; then
    [ -f $V/RSTM_BlackList.conf.orig ] || cp -p $B $V/RSTM_BlackList.conf.orig
    echo 'entry-hud.service/0/0' >> $B || ok=0
    echo "added to $B (copy of the original: $V/RSTM_BlackList.conf.orig)"
fi
sync
[ $ro = 1 ] && mount -o remount,ro / && echo "/ read-only again"
systemctl daemon-reload
systemctl start entry-hud.service
sleep 4
[ $ok = 1 ] || echo "COPY FAILED: check the lines below, or run uninstall_hud.sh"
grep ExecStart $H
echo "entry-hud.service: $(systemctl is-active entry-hud.service)"
md5sum $D/entryevo-guidance-forwarder $D/entryevo-guidance-forwarder.prev 2>/dev/null
tail -n 6 /tmp/entryevo-guidance-forwarder.log
echo "installed"
