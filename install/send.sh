#!/bin/bash
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# ON YOUR COMPUTER (macOS or Linux), ENET cable in, ignition on. Copies this folder to the head unit and runs one
# of its scripts there. Asks for the unit's root password once.
#   bash send.sh check                      can I reach the unit? (changes nothing)
#   bash send.sh ruler.sh surfaces          does this car's HUD answer? (draws nothing)
#   bash send.sh install_hud_app.sh         install everything; the unit reboots
#   bash send.sh install_hud.sh --gear --revs=6500,5500,6000 --mode --turn --visible=117,73     new options, no reboot
#   bash send.sh ruler.sh                   calibration grid on the HUD for 30 s
#   bash send.sh log                        the forwarder's last lines (drive mode value, indicator value, errors)
#   bash send.sh uninstall_hud.sh           remove everything; the unit reboots
# Another address: HU=root@192.168.x.x bash send.sh ...     Force the cable's own address: BIND=169.254.x.x
set -u
here="$(cd "$(dirname "$0")" && pwd)"
HU="${HU:-root@169.254.1.0}"
[ $# -ge 1 ] || { sed -n '3,12p' "$0"; exit 1; }

# Wi-Fi often has a 169.254 route too, so ssh must leave from the cable's address: the one the unit answers on.
BIND="${BIND:-}"
if [ -z "$BIND" ]; then
    for ip in $( (ifconfig 2>/dev/null || ip -4 addr) | grep -o 'inet 169\.254\.[0-9]*\.[0-9]*' | cut -d' ' -f2); do
        if nc -z -G 3 -s "$ip" "${HU#*@}" 22 2>/dev/null || nc -z -w 3 -s "$ip" "${HU#*@}" 22 2>/dev/null; then BIND=$ip; break; fi
    done
fi
[ -n "$BIND" ] || { echo "The head unit (${HU#*@}, port 22) does not answer. ENET cable in? Ignition on? Does your computer's"
                    echo "cable adapter have a 169.254.x.x address? (or set BIND=your.cable.address)"; exit 1; }
echo "Cable address $BIND -> $HU"

CM="/tmp/hud-send-$$"
# The unit's SSH server is old: it needs algorithms that new clients switch off by default.
OPTS=(-o ControlPath="$CM" -o HostKeyAlgorithms=+ssh-rsa -o PubkeyAuthentication=no
      -o KexAlgorithms=+diffie-hellman-group14-sha1,diffie-hellman-group1-sha1 -o ConnectTimeout=15)
trap 'ssh "${OPTS[@]}" -O exit "$HU" 2>/dev/null' EXIT
echo "== Log in (type the head unit's root password)"
ssh -fNM -o ControlPersist=600 -b "$BIND" "${OPTS[@]}" "$HU" || { echo "SSH login failed"; exit 1; }

case "$1" in
check)
    ssh "${OPTS[@]}" "$HU" 'echo "connected to: $(hostname)"; uname -srm; ls -d /opt/hmi/data/ro/Plugins /var/run/vmost_sockstream 2>&1'
    exit 0;;
log)
    ssh "${OPTS[@]}" "$HU" 'systemctl is-active entry-hud.service; tail -n 40 /tmp/entryevo-guidance-forwarder.log'
    exit 0;;
esac
[ -f "$here/$1" ] || { echo "no script $1 in $here"; exit 1; }
script=$1; shift
case "$*" in *[!A-Za-z0-9\ =:,+_.-]*) echo "odd characters in the options: nothing sent"; exit 1;; esac
echo "== Upload"
ssh "${OPTS[@]}" "$HU" 'rm -rf /tmp/hud && mkdir /tmp/hud' &&
    scp -O "${OPTS[@]}" "$here"/* "$HU:/tmp/hud/" || { echo "upload failed"; exit 1; }
echo "== Run $script $* on the unit"
ssh "${OPTS[@]}" "$HU" "sh /tmp/hud/$script $*"
