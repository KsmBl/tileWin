#!/bin/sh
# Screens plugged in and turned on and off, in a nested tileWin with two
# screens and "idle_timeout screen_off 2":
#  - a screen turned off by hand ("output … power off") is listed, off;
#  - after the idle time every screen is off;
#  - a screen plugged in while they are off comes on by itself within a few
#    seconds, the others stay off;
#  - a key turns the screens on again, but not the one turned off by hand;
#  - get_outputs tells which are off for the idle time (tw_blanked);
#  - the screen turned off by hand comes on again by hand;
#  - the next idle time turns off every screen, the one plugged in too;
#  - a screen pulled out while it is still tried again leaves nothing behind.
#
# usage: display_power.sh <build dir> <source dir>
set -u

build=$1
source_dir=$2
compositor=$build/sway/tilewin
msg=$build/swaymsg/tilewinmsg
keyboard=$build/tests/keyboard-tool

for needed in "$compositor" "$msg" "$keyboard"; do
	if [ ! -x "$needed" ]; then
		echo "$needed was not built: skipping"
		exit 77
	fi
done
for needed in dbus-run-session python3; do
	if ! command -v "$needed" >/dev/null 2>&1; then
		echo "$needed is not installed: skipping"
		exit 77
	fi
done
if [ -z "${XDG_RUNTIME_DIR:-}" ]; then
	echo "no XDG_RUNTIME_DIR: skipping"
	exit 77
fi

work=$(mktemp -d)
sock=$XDG_RUNTIME_DIR/tw-display-power-$$.sock
export XDG_CONFIG_HOME=$work/config XDG_STATE_HOME=$work/state
export XDG_CACHE_HOME=$work/cache XDG_DATA_HOME=$work/data
export TILEWIN_DATADIR=$source_dir TILEWIN_NO_APP_TWEAKS=1
mkdir -p "$XDG_CONFIG_HOME/tileWin" "$XDG_STATE_HOME" "$XDG_CACHE_HOME" "$XDG_DATA_HOME"

failures=0
fail() {
	echo "FAIL: $1"
	failures=$((failures + 1))
}
cleanup() {
	"$msg" -s "$sock" exit >/dev/null 2>&1
	sleep 0.5
	rm -rf "$work" "$sock"
}
trap cleanup EXIT INT TERM

cat > "$work/tilewin.conf" <<EOF
wallpaper solid #008080
session_restore no
panel_command true
animations off
idle_timeout screen_off 2
lock_command true
output HEADLESS-1 mode --custom 1280x720 pos 0 0
output HEADLESS-2 mode --custom 1280x720 pos 1280 0
exec sh -c 'printf %s "\$WAYLAND_DISPLAY" > $work/display'
EOF

env -u WAYLAND_DISPLAY -u DISPLAY \
	WLR_BACKENDS=headless WLR_HEADLESS_OUTPUTS=2 WLR_RENDERER=pixman \
	WLR_LIBINPUT_NO_DEVICES=1 SWAYSOCK="$sock" TILEWINSOCK="$sock" \
	"$(dirname "$0")/session.sh" "$compositor" -c "$work/tilewin.conf" > "$work/log" 2>&1 &

attempt=0
while [ ! -s "$work/display" ] && [ $attempt -lt 60 ]; do
	sleep 0.2
	attempt=$((attempt + 1))
done
if [ ! -s "$work/display" ]; then
	echo "the nested compositor never came up"
	tail -n 3 "$work/log"
	exit 1
fi
export WAYLAND_DISPLAY=$(cat "$work/display")
ipc() { "$msg" -s "$sock" "$@"; }

# "<name>:on|off|disabled ..." of every screen, by name
screens() {
	ipc -t get_outputs | python3 -I -c '
import json, sys
out = []
for o in sorted(json.load(sys.stdin), key=lambda o: o["name"]):
    state = "disabled" if not o.get("active") else "on" if o.get("power") else "off"
    out.append(o["name"] + ":" + state)
print(" ".join(out))'
}
state_of() { screens | tr ' ' '\n' | sed -n "s/^$1://p"; }
# the screens off only for the idle time, the lid or the power key (tw_blanked)
blanked() {
	ipc -t get_outputs | python3 -I -c '
import json, sys
print(" ".join(sorted(o["name"] for o in json.load(sys.stdin) if o.get("tw_blanked"))))'
}
# waits up to <seconds> for <name> to be <state>
wait_for() {
	attempt=0
	while [ "$(state_of "$1")" != "$2" ] && [ $attempt -lt $(($3 * 5)) ]; do
		sleep 0.2
		attempt=$((attempt + 1))
	done
	[ "$(state_of "$1")" = "$2" ]
}
wake() {
	"$keyboard" key none escape >/dev/null 2>&1
	sleep 0.5
}

echo "at the start: $(screens)"
ipc output HEADLESS-2 power off >/dev/null
sleep 0.3
echo "HEADLESS-2 turned off by hand: $(screens)"
[ "$(state_of HEADLESS-2)" = off ] || fail "a screen turned off by hand is not listed as off"
[ "$(state_of HEADLESS-1)" = on ] || fail "the other screen went off too"

sleep 3
echo "after the idle time: $(screens)"
[ "$(state_of HEADLESS-1)" = off ] || fail "the screen did not go off after the idle time"

ipc create_output >/dev/null
wait_for HEADLESS-3 on 5 || fail "a screen plugged in while the screens were off did not come on"
echo "plugged in while off: $(screens)"
[ "$(state_of HEADLESS-1)" = off ] || fail "plugging in a screen turned the others on"

wake
echo "after a key: $(screens)"
[ "$(state_of HEADLESS-1)" = on ] || fail "a key did not turn the screen on again"
[ "$(state_of HEADLESS-3)" = on ] || fail "the screen plugged in went off after a key"
[ "$(state_of HEADLESS-2)" = off ] || fail "the screen turned off by hand came on with the others"
[ -z "$(blanked)" ] || fail "screens are still reported as off for the idle time: $(blanked)"

# the screen turned off by hand comes on again by hand
ipc output HEADLESS-2 power on >/dev/null
wait_for HEADLESS-2 on 3 || fail "the screen turned off by hand did not come on again by hand"

# the next idle time turns off every screen, also the one plugged in, and get_outputs
# tells they are off for the idle time
sleep 3
echo "idle again: $(screens)"
for name in HEADLESS-1 HEADLESS-2 HEADLESS-3; do
	[ "$(state_of $name)" = off ] || fail "$name did not go off the second idle time"
done
[ "$(blanked)" = "HEADLESS-1 HEADLESS-2 HEADLESS-3" ] ||
	fail "get_outputs does not tell the screens are off for the idle time: $(blanked)"
wake
for name in HEADLESS-1 HEADLESS-2 HEADLESS-3; do
	[ "$(state_of $name)" = on ] || fail "$name did not come on after the second idle time"
done

# a screen pulled out while it is still being tried again (1, 3 and 7 s after it
# came) leaves nothing behind that fires later
ipc create_output >/dev/null
wait_for HEADLESS-4 on 5 || fail "the fourth screen did not come"
ipc output HEADLESS-4 unplug >/dev/null
sleep 8
ipc -t get_version >/dev/null 2>&1 || fail "tileWin died after a screen was pulled out"
[ -z "$(state_of HEADLESS-4)" ] || fail "the screen pulled out is still there"

if [ "$failures" -gt 0 ]; then
	echo "$failures check(s) failed"
	exit 1
fi
echo "all checks passed"
