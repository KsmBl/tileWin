#!/bin/bash
# The frames of the windows go along with them in the animations, on the GPU
# (gles2, where wlroots lets go of a buffer once it made a texture of it): the
# copy of a window that is animated has its title bar and edges, from the
# first frame on, for the slide to another workspace and for Win+D
# (showdesktop). The animations run 20 times slower, so the screen is read
# while they go. Skipped where the GPU renderer does not start.
#
# usage: anim_frames.sh <build dir> <source dir>
set -u

build=$1
source_dir=$2
compositor=$build/sway/tilewin
msg=$build/swaymsg/tilewinmsg

for needed in "$compositor" "$msg"; do
	if [ ! -x "$needed" ]; then
		echo "$needed was not built: skipping"
		exit 77
	fi
done
for needed in grim xfce4-terminal python3; do
	if ! command -v "$needed" >/dev/null 2>&1; then
		echo "$needed is not installed: skipping"
		exit 77
	fi
done
if ! python3 -c 'import PIL' 2>/dev/null; then
	echo "python3 has no PIL: skipping"
	exit 77
fi
if [ -z "${XDG_RUNTIME_DIR:-}" ]; then
	echo "no XDG_RUNTIME_DIR: skipping"
	exit 77
fi
. "$(dirname "$0")/wait.sh"

work=$(mktemp -d)
sock=$XDG_RUNTIME_DIR/tw-animframes-$$.sock
export XDG_CONFIG_HOME=$work/config XDG_STATE_HOME=$work/state
export XDG_CACHE_HOME=$work/cache XDG_DATA_HOME=$work/data
export TILEWIN_DATADIR=$source_dir TILEWIN_NO_APP_TWEAKS=1 GSETTINGS_BACKEND=memory
mkdir -p "$XDG_CONFIG_HOME/tileWin" "$XDG_STATE_HOME" "$XDG_CACHE_HOME" "$XDG_DATA_HOME"
# the title bar of Windows 95: navy, easy to find
echo win95 > "$XDG_CONFIG_HOME/tileWin/current-theme"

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
animations on
animation_speed 0.05
panel_command true
output HEADLESS-1 mode --custom 1280x720 pos 0 0
exec sh -c 'printf %s "\$WAYLAND_DISPLAY" > $work/display'
EOC
env -u WAYLAND_DISPLAY -u DISPLAY WLR_BACKENDS=headless WLR_HEADLESS_OUTPUTS=1 \
	WLR_RENDERER=gles2 WLR_LIBINPUT_NO_DEVICES=1 SWAYSOCK="$sock" TILEWINSOCK="$sock" \
	"$(dirname "$0")/session.sh" "$compositor" -c "$work/tilewin.conf" > "$work/log" 2>&1 &
if ! wait_for_file 12 "$work/display"; then
	echo "the GPU renderer did not start here: skipping"
	tail -n 3 "$work/log"
	exit 77
fi
export WAYLAND_DISPLAY=$(cat "$work/display")

# the pixels of the navy of a title bar on the screen
navy() {
	grim "$work/shot.png" 2>/dev/null || { echo 0; return; }
	python3 - "$work/shot.png" <<'PY'
import sys
from PIL import Image
im = Image.open(sys.argv[1]).convert("RGB")
print(sum(1 for r, g, b in im.getdata() if r < 40 and g < 40 and 100 < b < 160))
PY
}
navy_at_least() { [ "$(navy)" -ge "$1" ]; }

ipc exec "xfce4-terminal --disable-server -T one" >/dev/null
wait_until 20 navy_at_least 2000 || { echo "the window never came up"; exit 1; }
sleep 1
before=$(navy)

# ---- to another workspace: the copy that slides away has its title bar
ipc workspace 2 >/dev/null
sleep 0.15
during=$(navy)
[ "$during" -ge $((before * 2 / 3)) ] ||
	fail "the title bar is gone from the window sliding away ($during of $before pixels)"
sleep 6 # the slide, 20 times slower
ipc workspace 1 >/dev/null
sleep 8 # the slide back, 20 times slower
before=$(navy)
[ "$before" -ge 2000 ] || fail "back on the first workspace the window has no title bar ($before)"

# ---- Win+D: the copy that is minimized has its title bar
ipc showdesktop >/dev/null
sleep 0.15
during=$(navy)
[ "$during" -ge $((before * 2 / 3)) ] ||
	fail "the title bar is gone from the window minimized by showdesktop ($during of $before pixels)"

ipc -t get_version >/dev/null 2>&1 || fail "tileWin no longer answers"
if [ "$failures" -gt 0 ]; then
	echo "$failures check(s) failed"
	exit 1
fi
echo "all checks passed"
