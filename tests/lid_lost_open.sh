#!/bin/sh
# The event of the lid opening lost (firmware that reports the lid wrongly once
# a boot): with "lid_action closed screen_off" closing the lid turns the
# screens off and locks, and only the opening turned them on again, so a lost
# one left a computer that looked dead until it was turned off. In a nested
# tileWin with a stand-in logind on a bus of its own (it takes over the lid
# from logind; its screen, not a built-in one, counts as docked, hence
# "docked screen_off" too) and a lid in a directory of its own (TILEWIN_ACPI_LID, as
# /proc/acpi/button/lid tells it), the lid closed by "lid closed":
#  - the screens go off and the session is locked;
#  - a key while the lid still reads closed leaves them off;
#  - a key once it reads open turns them on, though no event said so;
#  - closed again and read open, waking from sleep turns them on too.
#
# usage: lid_lost_open.sh <build dir> <source dir>
set -u

build=$1
source_dir=$2
compositor=$build/sway/tilewin
msg=$build/swaymsg/tilewinmsg
keys=$build/tests/keyboard-tool

for needed in "$compositor" "$msg" "$keys"; do
	if [ ! -x "$needed" ]; then
		echo "$needed was not built: skipping"
		exit 77
	fi
done
for needed in dbus-daemon gdbus python3; do
	if ! command -v "$needed" >/dev/null 2>&1; then
		echo "$needed is not installed: skipping"
		exit 77
	fi
done
if ! python3 -c 'from gi.repository import Gio' 2>/dev/null; then
	echo "no GObject introspection for Python: skipping"
	exit 77
fi
if [ -z "${XDG_RUNTIME_DIR:-}" ]; then
	echo "no XDG_RUNTIME_DIR: skipping"
	exit 77
fi
. "$(dirname "$0")/wait.sh"

work=$(mktemp -d)
sock=$XDG_RUNTIME_DIR/tw-lid-$$.sock
export XDG_CONFIG_HOME=$work/config XDG_STATE_HOME=$work/state
export XDG_CACHE_HOME=$work/cache XDG_DATA_HOME=$work/data
export TILEWIN_DATADIR=$source_dir TILEWIN_NO_APP_TWEAKS=1 GSETTINGS_BACKEND=memory
export TILEWIN_ACPI_LID=$work/acpi
mkdir -p "$XDG_CONFIG_HOME/tileWin" "$XDG_STATE_HOME" "$XDG_CACHE_HOME" "$XDG_DATA_HOME" \
	"$work/acpi/LID0" "$work/logind"
lid() { printf 'state:      %s\n' "$1" > "$work/acpi/LID0/state"; }
lid open

failures=0
fail() {
	echo "FAIL: $1"
	failures=$((failures + 1))
}
ipc() { "$msg" -s "$sock" "$@"; }
cleanup() {
	ipc exit >/dev/null 2>&1
	sleep 0.5
	kill $(jobs -p) 2>/dev/null
	rm -rf "$work" "$sock"
}
trap cleanup EXIT
trap 'exit 1' INT TERM

# the system bus of this test, and logind on it
dbus-daemon --session --nofork --print-address=1 > "$work/bus" 2>/dev/null &
wait_for_file 5 "$work/bus" || { echo "no private bus"; exit 1; }
export DBUS_SYSTEM_BUS_ADDRESS=$(cat "$work/bus")
python3 "$(dirname "$0")/fake_logind.py" "$work/logind" &
wait_until 5 test -e "$work/logind/ready" || { echo "the stand-in logind did not come up"; exit 1; }

cat > "$work/tilewin.conf" <<EOC
wallpaper solid #204070
session_restore no
remember_windows no
animations off
polkit_agent disable
panel_command true
lid_action closed screen_off
lid_action docked screen_off
lock_command echo locked >> $work/locks
output HEADLESS-1 mode --custom 1280x720 pos 0 0
exec sh -c 'printf %s "\$WAYLAND_DISPLAY" > $work/display'
EOC
env -u WAYLAND_DISPLAY -u DISPLAY \
	WLR_BACKENDS=headless WLR_HEADLESS_OUTPUTS=1 WLR_RENDERER=pixman \
	WLR_LIBINPUT_NO_DEVICES=1 SWAYSOCK="$sock" TILEWINSOCK="$sock" \
	"$(dirname "$0")/session.sh" "$compositor" -c "$work/tilewin.conf" > "$work/log" 2>&1 &
if ! wait_for_file 12 "$work/display"; then
	echo "the nested compositor never came up"
	tail -n 3 "$work/log"
	exit 1
fi
export WAYLAND_DISPLAY=$(cat "$work/display")

screen() {
	ipc -t get_outputs | python3 -I -c '
import json, sys
print("on" if all(o.get("power") for o in json.load(sys.stdin)) else "off")'
}
screen_is() { [ "$(screen)" = "$1" ]; }
press() { "$keys" key none a >/dev/null 2>&1; }

wait_until 5 grep -q "Inhibit handle-lid-switch" "$work/logind/calls" ||
	fail "tileWin did not take the lid over from logind"
screen_is on || fail "the screen is not on at the start"

# closed: off and locked
lid closed
ipc lid closed >/dev/null
wait_until 5 screen_is off || fail "closing the lid did not turn the screen off"
wait_until 5 grep -q locked "$work/locks" || fail "closing the lid did not lock"

# a key while it still reads closed: still off
sleep 2.2
press
sleep 1
screen_is off || fail "a key turned the screen on with the lid closed"

# opened without an event: a key turns it on
lid open
sleep 2.2 # the lid is read again at most every 2 seconds
press
wait_until 5 screen_is on || fail "with the lid open but no event, a key did not turn the screen on"

# closed again, opened without an event across a sleep: waking turns it on
lid closed
ipc lid closed >/dev/null
wait_until 5 screen_is off || fail "closing the lid a second time did not turn the screen off"
lid open
gdbus call -a "$DBUS_SYSTEM_BUS_ADDRESS" -d org.freedesktop.login1 -o /org/freedesktop/login1 \
	-m org.tilewin.test.Sleep true >/dev/null
sleep 0.3
gdbus call -a "$DBUS_SYSTEM_BUS_ADDRESS" -d org.freedesktop.login1 -o /org/freedesktop/login1 \
	-m org.tilewin.test.Sleep false >/dev/null
wait_until 5 screen_is on || fail "with the lid open but no event, waking from sleep did not turn the screen on"

# and the lid by hand: closed, then open
ipc lid closed >/dev/null
wait_until 5 screen_is off || fail "lid closed did not turn the screen off"
ipc lid open >/dev/null
wait_until 5 screen_is on || fail "lid open did not turn the screen on"
ipc lid ajar 2>/dev/null | grep -q '"success": false' || fail "lid takes something that is not closed or open"

ipc -t get_version >/dev/null 2>&1 || fail "tileWin no longer answers"
if [ "$failures" -gt 0 ]; then
	echo "$failures check(s) failed"
	exit 1
fi
echo "all checks passed"
