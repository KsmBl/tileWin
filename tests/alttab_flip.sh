#!/bin/sh
# Alt+Tab as Flip 3D, with Alt held as a person does: the stack slides and
# keeps the wash and the title band as they were (only the cards are built
# again for each step of the slide), so the title has to change with the
# window in front all the same, and letting go of Alt has to focus that one.
# Three windows of one color each, Red, Green and Blue, opened in that order:
# Alt+Tab shows Green in front, a second Tab Red, and Red gets the focus.
#
# usage: alttab_flip.sh <build dir> <source dir>
set -u
. "$(dirname "$0")/wait.sh"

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
for needed in dbus-run-session grim python3; do
	if ! command -v "$needed" >/dev/null 2>&1; then
		echo "$needed is not installed: skipping"
		exit 77
	fi
done
if ! python3 -c 'import gi; gi.require_version("Gtk", "4.0")' 2>/dev/null; then
	echo "no GTK 4 for Python: skipping"
	exit 77
fi
if [ -z "${XDG_RUNTIME_DIR:-}" ]; then
	echo "no XDG_RUNTIME_DIR: skipping"
	exit 77
fi

work=$(mktemp -d)
sock=$XDG_RUNTIME_DIR/tw-alttabflip-$$.sock
export XDG_CONFIG_HOME=$work/config XDG_STATE_HOME=$work/state
export XDG_CACHE_HOME=$work/cache XDG_DATA_HOME=$work/data
export TILEWIN_DATADIR=$source_dir TILEWIN_NO_APP_TWEAKS=1 GSETTINGS_BACKEND=memory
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
trap cleanup EXIT
trap 'exit 1' INT TERM

cat > "$work/tilewin.conf" <<EOC
wallpaper solid #204070
session_restore no
remember_windows no
animations on
alttab_style flip3d
bindsym Mod1+Tab alttab next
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
ipc() { "$msg" -s "$sock" "$@"; }

focused() {
	ipc -t get_tree | python3 -c '
import json, sys
def walk(n):
	for c in n.get("nodes", []) + n.get("floating_nodes", []):
		if c.get("focused") and c.get("pid"):
			print(c.get("name"))
		walk(c)
walk(json.load(sys.stdin))'
}
is_focused() { [ "$(focused)" = "$1" ]; }
# the band of the title of the window in front (82% down the screen, 46 high)
band() { grim -g "0,590 1280x46" -t ppm - 2>/dev/null | cksum; }
whole() { grim -t ppm - 2>/dev/null | cksum; }
differs_from() { [ "$(band)" != "$1" ]; }

ipc theme win7 >/dev/null
wait_until 5 grep -qx win7 "$XDG_CONFIG_HOME/tileWin/current-theme"
for w in "Red #d02020" "Green #20a020" "Blue #2040d0"; do
	set -- $w
	ipc exec "python3 $source_dir/tests/color_window.py $1 '$2'" >/dev/null
	wait_until 20 is_focused "$1" || { echo "the window $1 never came up"; exit 1; }
done
[ "$(focused)" = Blue ] || fail "Blue, opened last, does not have the focus ($(focused))"
wait_still 5 whole
desktop=$(band)

"$keys" down alt key none tab wait 3000 key none tab wait 3000 up alt &
tool=$!
if wait_until 3 differs_from "$desktop" && wait_still 3 band; then
	first=$(band)
	if wait_until 4 differs_from "$first" && wait_still 3 band; then
		second=$(band)
		[ "$second" != "$desktop" ] || fail "the stack went away before Alt was let go"
	else
		fail "the title did not change for the next window in front"
	fi
else
	fail "Flip 3D did not come up with Alt+Tab"
fi
wait "$tool"
wait_until 3 is_focused Red
[ "$(focused)" = Red ] || fail "letting go of Alt after two Tabs did not focus Red ($(focused))"
wait_still 5 whole
[ "$(band)" = "$desktop" ] || fail "the title band stayed after Alt was let go"

ipc -t get_version >/dev/null 2>&1 || fail "tileWin no longer answers"
if [ "$failures" -gt 0 ]; then
	echo "$failures check(s) failed"
	exit 1
fi
echo "all checks passed"
