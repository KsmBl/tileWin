#!/bin/sh
# A window made only wider or narrower keeps the left and the right strip of
# its frame as they were drawn (the right one only moves to the new edge): the
# frame then has to look exactly as one drawn whole at that size. For a few
# themes with frames of their own (a bevel, a gradient, glass), a window is
# made wider and narrower, and each time the picture is compared with the same
# window after a change of its height and back, which draws all of its frame
# again.
#
# usage: frame_resize.sh <build dir> <source dir>
set -u
. "$(dirname "$0")/wait.sh"

build=$1
source_dir=$2
compositor=$build/sway/tilewin
msg=$build/swaymsg/tilewinmsg

if [ ! -x "$compositor" ] || [ ! -x "$msg" ]; then
	echo "tileWin was not built: skipping"
	exit 77
fi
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
sock=$XDG_RUNTIME_DIR/tw-frameresize-$$.sock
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
# the window with its frame: x y width height, the title bar included
window() {
	ipc -t get_tree | python3 -c '
import json, sys
def walk(n):
	for c in n.get("nodes", []) + n.get("floating_nodes", []):
		if c.get("name") == "Frame" and c.get("pid"):
			r, d = c["rect"], c["deco_rect"]
			print(r["x"], d["y"], r["width"], r["height"] + d["height"])
		walk(c)
walk(json.load(sys.stdin))'
}
# a picture of the window and its frame, and some room around it for the
# borders that reach out (not the whole screen: the clock of the taskbar)
shot() {
	set -- $(window)
	[ $# -eq 4 ] || return 1
	grim -g "$(($1 - 12)),$(($2 - 12)) $(($3 + 24))x$(($4 + 24))" -t ppm - 2>/dev/null | cksum
}
sized() { # <width> <height>
	[ "$(window | cut -d' ' -f3,4)" = "$1 $2" ]
}
# resizes the window and waits until it has that size and the screen is still
size() { # <width> <height>
	ipc "[title=Frame] resize set $1 $2" >/dev/null
	wait_until 5 sized "$1" "$2" || fail "the window did not get to $1x$2"
	wait_still 5 shot
}

ipc exec "python3 $source_dir/tests/color_window.py Frame '#d0d0d0'" >/dev/null
wait_until 20 sh -c "[ -n \"\$('$msg' -s '$sock' -t get_tree | grep '\"name\": *\"Frame\"')\" ]" || {
	echo "the window never came up"
	exit 1
}

for theme in win95 win7 vista winxp win11; do
	ipc theme "$theme" >/dev/null
	wait_until 5 grep -qx "$theme" "$XDG_CONFIG_HOME/tileWin/current-theme"
	ipc '[title=Frame] move position 100 80' >/dev/null
	size 400 300
	for width in 640 520 700; do
		size "$width" 300 # only the width: the sides are not drawn again
		moved=$(shot)
		size "$width" 301 # the height too: all of the frame is drawn again
		size "$width" 300
		whole=$(shot)
		if [ "$moved" != "$whole" ]; then
			fail "$theme: the frame made $width wide differs from one drawn whole at that size"
		fi
	done
	echo "$theme: done"
done

ipc -t get_version >/dev/null 2>&1 || fail "tileWin no longer answers"
if [ "$failures" -gt 0 ]; then
	echo "$failures check(s) failed"
	exit 1
fi
echo "all checks passed"
