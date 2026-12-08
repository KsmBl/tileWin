#!/bin/bash
# The close button of a desktop in the task view (Win+Tab) shows over the copy
# of the desktop when the pointer is on it, even where a window of the desktop
# covers that corner (the copy was over the button and hid it: with a picture
# wallpaper, as Windows 11's, always); a window reaching past the screen stays
# inside its desktop's copy.
#
# usage: taskview_desk_close.sh <build dir> <source dir>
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
sock=$XDG_RUNTIME_DIR/tw-tvclose-$$.sock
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
ipc mode window >/dev/null 2>&1

has() { ipc -t get_tree | grep -q "\"name\": \"$1\""; }
# three desktops with a window each; the one of desktop 2 green, at the right
# of the screen and past it, so it covers the corner the close button is in
for ws in 1 2 3; do
	ipc workspace $ws >/dev/null
	color='#808080'
	[ $ws = 2 ] && color='#00ff00'
	python3 -I "$source_dir/tests/color_window.py" w$ws "$color" >/dev/null 2>&1 &
	wait_until 10 has w$ws || fail "window w$ws never came up"
	ipc "[title=\"^w$ws\$\"] move to workspace $ws" >/dev/null
	if [ $ws = 2 ]; then
		ipc '[title="^w2$"] floating enable, resize set 1280 720, move position 560 0' >/dev/null
	fi
done
ipc workspace 1 >/dev/null
sleep 0.5

# the color at x y, as rrggbb
at() { grim -g "$1,$2 1x1" -t ppm - 2>/dev/null | tail -c 3 | od -An -tx1 | tr -d ' \n'; }
screen() { grim -t ppm - 2>/dev/null | md5sum; }
ipc taskview >/dev/null
wait_still 10 screen
# the desktops: 200 wide, 24 apart, the first of the four (with New desktop) at 204, y 560
[ "$(at 600 600)" = 00ff00 ] || fail "desktop 2 does not show its green window: $(at 600 600)"
[ "$(at 600 550)" != 00ff00 ] || fail "the window of desktop 2 reaches out above its copy"
[ "$(at 640 600)" != 00ff00 ] || fail "the window of desktop 2 reaches out right of its copy"
"$pointer" 1280 720 move 528 620 wait 4000 >/dev/null 2>&1 &
mover=$!
wait_still 10 screen
# the close button: 22 wide at 4 from the top right of the copy; the X crosses its middle
middle=$(at 613 575)
corner=$(at 607 569)
echo "close button: middle $middle, inside $corner"
[ "$middle" != 00ff00 ] && [ "$corner" != 00ff00 ] ||
	fail "the close button of desktop 2 is hidden under its window"
wait $mover

ipc -t get_version >/dev/null 2>&1 || fail "tileWin no longer answers"
[ "$failures" -eq 0 ] && echo "all checks passed" || echo "$failures check(s) failed"
[ "$failures" -eq 0 ]
