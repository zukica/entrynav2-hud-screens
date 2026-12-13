#!/bin/sh
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# ON the head unit: remove the HUD forwarder, entry-hud.service and the iDrive app "HUD". Reboots at the end
# (iDrive drops a plugin only at start). CarPlay turn arrows on the HUD go with it: they are drawn by this forwarder.
# entry-carplay itself (/opt/entry-carplay/entry_carplay, its service and plugin) is not touched.
set -u
systemctl stop entry-hud.service 2>/dev/null
ro=0
grep -q ' / [^ ]* ro[, ]' /proc/mounts && ro=1
[ $ro = 1 ] && { mount -o remount,rw / || { echo "/ not writable: nothing removed"; systemctl start entry-hud.service; exit 1; }; }
B=/usr/local/etc/RSTM_BlackList.conf
if [ -f $B ]; then
    grep -v '^entry-hud.service/' $B > /tmp/rstm.hud && cat /tmp/rstm.hud > $B
    rm -f /tmp/rstm.hud
fi
rm -rf /opt/hmi/data/ro/Plugins/EntryHud
rm -f /etc/systemd/system/entry-hud.service /etc/systemd/system/multi-user.target.wants/entry-hud.service
rm -f /opt/entry-carplay/entryevo-guidance-forwarder /opt/entry-carplay/entryevo-guidance-forwarder.prev
rmdir /opt/entry-carplay 2>/dev/null     # only if nothing else lives there
sync
[ $ro = 1 ] && mount -o remount,ro / && echo "/ read-only again"
rm -rf /var/local/data/EntryHud
rm -f /tmp/entryevo-guidance-forwarder.log
systemctl daemon-reload
echo "removed; rebooting the head unit in 5 s"
sleep 5
systemctl --force reboot
