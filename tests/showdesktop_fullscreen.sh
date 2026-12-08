#!/bin/bash
# Show desktop (Win+D) with a window full screen, as a video in a browser: it
# goes away with the others and the desktop shows; Win+D again brings it back,
# still full screen and on top. A window opened while it is minimized shows
# and has the focus. (The binding is that of windowmode.conf.) It used to be left out, so Win+D did nothing
# while a video played full screen.
#
# usage: showdesktop_fullscreen.sh <build dir> <source dir>
set -u
. "$(dirname "$0")/wait.sh"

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
for needed in grim python3; do
	if ! command -v "$needed" >/dev/null 2>&1; then
		echo "$needed is not installed: skipping"
		exit 77
	fi
done
if ! python3 -I -c 'import gi; gi.require_version("Gtk", "4.0"); from gi.repository import Gtk' 2>/dev/null; then
	echo "python3-gobject with GTK 4 is not installed: skipping"
	exit 77
fi
if [ -z "${XDG_RUNTIME_DIR:-}" ]; then
	echo "no XDG_RUNTIME_DIR: skipping"
	exit 77
fi

work=$(mktemp -d)
sock=$XDG_RUNTIME_DIR/tw-sdfull-$$.sock
export XDG_CONFIG_HOME=$work/config XDG_STATE_HOME=$work/state
export XDG_CACHE_HOME=$work/cache XDG_DATA_HOME=$work/data
export TILEWIN_DATADIR=$source_dir TILEWIN_NO_APP_TWEAKS=1 GSETTINGS_BACKEND=memory
export GTK_A11Y=none NO_AT_BRIDGE=1
mkdir -p "$XDG_CONFIG_HOME/tileWin" "$XDG_STATE_HOME" "$XDG_CACHE_HOME" "$XDG_DATA_HOME"

failures=0
fail() {
	echo "FAIL: $1"
	failures=$((failures + 1))
}
ipc() { "$msg" -s "$sock" "$@"; }
cleanup() {
	ipc exit >/dev/null 2>&1
	sleep 0.5
	rm -rf "$work" "$sock"
}
trap cleanup EXIT
trap 'exit 1' INT TERM

cat > "$work/tilewin.conf" <<EOC
wallpaper solid #204070
session_restore no
remember_windows no
animations off
panel_command true
bindsym Mod4+d showdesktop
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

# minimized fullscreen_mode of the window titled $1
state() {
	ipc -t get_tree | python3 -c '
import json, sys
def walk(n):
    yield n
    for c in n.get("nodes", []) + n.get("floating_nodes", []):
        yield from walk(c)
for c in walk(json.load(sys.stdin)):
    if c.get("name") == sys.argv[1]:
        print(str(c.get("minimized", c.get("tw_minimized", False))).lower(), c.get("fullscreen_mode"))
' "$1"
}
# the color in the middle of the screen, as rrggbb
middle() {
	grim -g "640,360 1x1" -t ppm - 2>/dev/null | tail -c 3 | od -An -tx1 | tr -d ' \n'
}

python3 -I "$source_dir/tests/color_window.py" video '#ff0000' > /dev/null 2>&1 &
wait_until 10 sh -c "'$msg' -s '$sock' -t get_tree | grep -q '\"name\": \"video\"'" ||
	fail "the window never came up"
ipc '[title="^video$"] focus, fullscreen enable' > /dev/null
wait_until 5 sh -c "[ \"\$(grim -g '640,360 1x1' -t ppm - 2>/dev/null | tail -c 3 | od -An -tx1 | tr -d ' \n')\" = ff0000 ]" ||
	fail "the window did not go full screen red: $(middle)"
echo "full screen: $(state video), the middle $(middle)"

"$keyboard" key super d > /dev/null 2>&1
wait_until 5 sh -c "[ \"\$(grim -g '640,360 1x1' -t ppm - 2>/dev/null | tail -c 3 | od -An -tx1 | tr -d ' \n')\" = 204070 ]" ||
	fail "Win+D did not show the desktop over the full screen window: the middle is $(middle)"
echo "after Win+D: $(state video), the middle $(middle)"
case "$(state video)" in
	true*) ;;
	*) fail "Win+D did not minimize the full screen window: $(state video)" ;;
esac

# a window opened meanwhile shows and has the focus: the hidden one is in no way
python3 -I "$source_dir/tests/color_window.py" other '#00ff00' > /dev/null 2>&1 &
other=$!
wait_until 10 sh -c "'$msg' -s '$sock' -t get_tree | grep -q '\"name\": \"other\"'" ||
	fail "the other window never came up"
ipc '[title="^other$"] move position 440 260' > /dev/null
wait_until 5 sh -c "[ \"\$(grim -g '640,360 1x1' -t ppm - 2>/dev/null | tail -c 3 | od -An -tx1 | tr -d ' \n')\" = 00ff00 ]" ||
	fail "a window opened while the full screen one was minimized did not show: $(middle)"
ipc -t get_tree | grep -q '"focused": true, "name": "other"\|"name": "other".*"focused": true' ||
	ipc -t get_tree | python3 -c '
import json, sys
def walk(n):
    yield n
    for c in n.get("nodes", []) + n.get("floating_nodes", []):
        yield from walk(c)
sys.exit(0 if any(c.get("focused") and c.get("name") == "other" for c in walk(json.load(sys.stdin))) else 1)' ||
	fail "the window opened meanwhile did not get the focus"
kill $other

"$keyboard" key super d > /dev/null 2>&1
wait_until 5 sh -c "[ \"\$(grim -g '640,360 1x1' -t ppm - 2>/dev/null | tail -c 3 | od -An -tx1 | tr -d ' \n')\" = ff0000 ]" ||
	fail "Win+D again did not bring the full screen window back: the middle is $(middle)"
echo "after Win+D again: $(state video), the middle $(middle)"
[ "$(state video)" = "false 1" ] || fail "it did not come back full screen: $(state video)"

ipc -t get_version > /dev/null 2>&1 || fail "tileWin no longer answers"
[ "$failures" -eq 0 ] && echo "all checks passed" || echo "$failures check(s) failed"
[ "$failures" -eq 0 ]
