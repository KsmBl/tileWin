#!/bin/bash
# The Start menu opened over a full screen window (a video, a game) brings the
# taskbar up with it, as on Windows: over the full screen window, and gone again
# when the menu closes. It used to stay hidden under the window.
#
# usage: startmenu_fullscreen.sh <build dir> <source dir>
set -u
. "$(dirname "$0")/wait.sh"

build=$1
source_dir=$2
compositor=$build/sway/tilewin
msg=$build/swaymsg/tilewinmsg
keyboard=$build/tests/keyboard-tool
panel=$build/panel/tilewin-panel

for needed in "$compositor" "$msg" "$keyboard" "$panel"; do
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
sock=$XDG_RUNTIME_DIR/tw-smfull-$$.sock
export XDG_CONFIG_HOME=$work/config XDG_STATE_HOME=$work/state
export XDG_CACHE_HOME=$work/cache XDG_DATA_HOME=$work/data
export TILEWIN_DATADIR=$source_dir TILEWIN_NO_APP_TWEAKS=1 GSETTINGS_BACKEND=memory
export GTK_A11Y=none NO_AT_BRIDGE=1
mkdir -p "$XDG_CONFIG_HOME/tileWin" "$XDG_STATE_HOME" "$XDG_CACHE_HOME" "$XDG_DATA_HOME"
cp "$source_dir/config/taskbar.conf" "$XDG_CONFIG_HOME/tileWin/taskbar.conf"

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
panel_command $panel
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

screen() { grim -t ppm - 2>/dev/null | md5sum; }
# the colour of the taskbar's right end (the clock), away from the Start menu
corner() {
	grim -g "1200,710 1x1" -t ppm - 2>/dev/null | tail -c 3 | od -An -tx1 | tr -d ' \n'
}
wait_still 15 screen
[ "$(corner)" != ff0000 ] || fail "the taskbar does not show without a window"

python3 -I "$source_dir/tests/color_window.py" video '#ff0000' > /dev/null 2>&1 &
video=$!
wait_until 10 sh -c "'$msg' -s '$sock' -t get_tree | grep -q '\"name\": \"video\"'" ||
	fail "the window never came up"
ipc '[title="^video$"] focus, fullscreen enable' > /dev/null
wait_until 5 sh -c "[ \"\$(grim -g '1200,710 1x1' -t ppm - 2>/dev/null | tail -c 3 | od -An -tx1 | tr -d ' \n')\" = ff0000 ]" ||
	fail "the full screen window does not cover the taskbar: $(corner)"

ipc panel startmenu toggle > /dev/null
wait_until 5 sh -c "[ \"\$(grim -g '1200,710 1x1' -t ppm - 2>/dev/null | tail -c 3 | od -An -tx1 | tr -d ' \n')\" != ff0000 ]" ||
	fail "the taskbar did not come up with the Start menu over the full screen window"

"$keyboard" key none escape > /dev/null 2>&1
wait_until 5 sh -c "[ \"\$(grim -g '1200,710 1x1' -t ppm - 2>/dev/null | tail -c 3 | od -An -tx1 | tr -d ' \n')\" = ff0000 ]" ||
	fail "the taskbar stayed over the full screen window after the Start menu closed: $(corner)"
kill $video 2>/dev/null

ipc -t get_version > /dev/null 2>&1 || fail "tileWin no longer answers"
if [ "$failures" -gt 0 ]; then
	echo "$failures check(s) failed"
	exit 1
fi
echo "all checks passed"
