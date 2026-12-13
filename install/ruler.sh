#!/bin/sh
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# ON the head unit, car parked: calibration for --visible=W,H. Shows a grid on the HUD picture for 30 s, then puts
# the normal HUD back (also if the link drops). Nothing is stored.
#   sh ruler.sh            the grid: a line every 10 px, amber at x=50, x=100 and y=50. PHOTOGRAPH IT, count the lines.
#   sh ruler.sh surfaces   asks the cluster for the size of every HUD drawing surface, draws nothing
S=$(cd "$(dirname "$0")" && pwd)
export LD_LIBRARY_PATH=/usr/lib:/usr/local/lib
chmod 755 "$S/f54-most-probe"
WAS=$(systemctl is-active entry-hud.service)
restore() {
    trap '' HUP INT TERM PIPE
    killall f54-most-probe 2>/dev/null && sleep 3     # SIGTERM: the probe stops and clears the HUD
    "$S/f54-most-probe" clear > /tmp/hud-ruler-clear.txt 2>&1
    case "$WAS" in active|activating) systemctl start entry-hud.service;; esac
    echo "HUD cleared; entry-hud.service: $(systemctl is-active entry-hud.service) (was $WAS)" 2>/dev/null
}
trap restore EXIT
trap 'exit 1' HUP INT TERM PIPE
systemctl stop entry-hud.service 2>/dev/null
sleep 2
if [ "${1:-}" = surfaces ]; then
    "$S/f54-most-probe" surfaces 2>&1 | head -n 80
else
    "$S/f54-most-probe" ruler 30 2>&1 | head -n 20
fi
