#!/bin/sh
# The task view (Win+Tab) keeps the picture of its chrome and draws again only
# what the hover changed. So, in a nested tileWin with two windows of one
# color, the pointer over a window lights its card up, over the next one that
# one; leaving them both brings back exactly the picture there was before, and
# going back over the first exactly the one it had (nothing piles up where
# only a part is drawn again, its backdrop being see-through).
#
# usage: taskview_chrome.sh <build dir> <source dir>
set -u
. "$(dirname "$0")/wait.sh"

build=$1
source_dir=$2
compositor=$build/sway/tilewin
msg=$build/swaymsg/tilewinmsg
pointer=$build/tests/pointer-tool

for needed in "$compositor" "$msg" "$pointer"; do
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
sock=$XDG_RUNTIME_DIR/tw-tvchrome-$$.sock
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
animations off
panel_command true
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
has_window() { ipc -t get_tree | grep -qE "\"name\": *\"$1\""; }

# The box of the pixels of a color above the strip of desktops (y < 540):
# "x y width height", nothing if there are none. Arguments: r g b.
find_color() {
	grim -t ppm - 2>/dev/null | python3 -c '
import sys
r, g, b = (int(v) for v in sys.argv[1:4])
data = sys.stdin.buffer.read()
fields, pos = [], 0
while len(fields) < 4:
	while data[pos:pos + 1].isspace():
		pos += 1
	start = pos
	while not data[pos:pos + 1].isspace():
		pos += 1
	fields.append(data[start:pos])
w, h = int(fields[1]), int(fields[2])
px = data[pos + 1:]
xs, ys = [], []
for y in range(0, min(h, 540), 2):
	row = y * w * 3
	for x in range(0, w, 2):
		i = row + x * 3
		if abs(px[i] - r) < 12 and abs(px[i + 1] - g) < 12 and abs(px[i + 2] - b) < 12:
			xs.append(x)
			ys.append(y)
if xs:
	print(min(xs), min(ys), max(xs) - min(xs) + 1, max(ys) - min(ys) + 1)' "$@"
}
region() { # <x y w h>: the checksum of that part of the screen
	set -- $1
	grim -g "$1,$2 ${3}x$4" -t ppm - 2>/dev/null | cksum
}

ipc exec "python3 $source_dir/tests/color_window.py Red '#d02020'" >/dev/null
wait_until 20 has_window Red || { echo "the red window never came up"; exit 1; }
ipc exec "python3 $source_dir/tests/color_window.py Green '#20a020'" >/dev/null
wait_until 20 has_window Green || { echo "the green window never came up"; exit 1; }
sleep 1

ipc taskview >/dev/null
"$pointer" 1280 720 move 8 8 >/dev/null 2>&1
sleep 1.5
red=$(find_color 208 32 32)
green=$(find_color 32 160 32)
if [ -z "$red" ] || [ -z "$green" ]; then
	fail "the task view does not show the red and the green window ($red / $green)"
else
	# the cards of both with room around them for the light of the hover
	area=$(python3 -c '
import sys
a = [int(v) for v in sys.argv[1].split()]
b = [int(v) for v in sys.argv[2].split()]
x0, y0 = min(a[0], b[0]) - 40, min(a[1], b[1]) - 60
x1, y1 = max(a[0] + a[2], b[0] + b[2]) + 40, max(a[1] + a[3], b[1] + b[3]) + 40
print(max(0, x0), max(0, y0), x1 - max(0, x0), y1 - max(0, y0))' "$red" "$green")
	centre() { set -- $1; echo "$(($1 + $3 / 2)) $(($2 + $4 / 2))"; }
	still() { region "$area"; }
	wait_still 5 still
	before=$(region "$area")
	"$pointer" 1280 720 move $(centre "$red") >/dev/null 2>&1
	wait_still 5 still
	over_red=$(region "$area")
	[ "$over_red" != "$before" ] || fail "the pointer over the red window does not light its card up"
	"$pointer" 1280 720 move $(centre "$green") >/dev/null 2>&1
	wait_still 5 still
	over_green=$(region "$area")
	[ "$over_green" != "$over_red" ] || fail "the pointer over the green window does not light its card up"
	"$pointer" 1280 720 move 8 8 >/dev/null 2>&1
	wait_still 5 still
	[ "$(region "$area")" = "$before" ] ||
		fail "leaving the cards does not bring back the picture there was before"
	"$pointer" 1280 720 move $(centre "$red") >/dev/null 2>&1
	wait_still 5 still
	[ "$(region "$area")" = "$over_red" ] ||
		fail "back over the red window the picture is not the one it had"
fi

# and a second later (the view looks whether the windows changed) still so
sleep 1.5
[ "$(region "${area:-0 0 1 1}")" = "${over_red:-}" ] ||
	fail "a second later the picture over the red window changed"

ipc -t get_version >/dev/null 2>&1 || fail "tileWin no longer answers"
if [ "$failures" -gt 0 ]; then
	echo "$failures check(s) failed"
	exit 1
fi
echo "all checks passed"
