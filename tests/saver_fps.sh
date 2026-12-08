#!/bin/bash
# The frame rate of tilewin-screensaver in a nested tileWin whose screen shows
# 60 frames a second: one frame for each the screen shows (it used to wait 33
# ms after drawing each, so it ran at 30 at best and slower the longer a frame
# took), and with "fps 30" in its block about 30, also for a saver that takes
# a while to draw a frame.
#
# usage: saver_fps.sh <build dir> <source dir>
set -u

build=$1
source_dir=$2
compositor=$build/sway/tilewin
saver=$build/screensaver/tilewin-screensaver
msg=$build/swaymsg/tilewinmsg

for needed in "$compositor" "$saver" "$msg"; do
	if [ ! -x "$needed" ]; then
		echo "$needed was not built: skipping"
		exit 77
	fi
done
if [ -z "${XDG_RUNTIME_DIR:-}" ]; then
	echo "no XDG_RUNTIME_DIR: skipping"
	exit 77
fi
. "$(dirname "$0")/wait.sh"

work=$(mktemp -d)
sock=$XDG_RUNTIME_DIR/tw-saverfps-$$.sock
export XDG_CONFIG_HOME=$work/config XDG_STATE_HOME=$work/state
export XDG_CACHE_HOME=$work/cache XDG_DATA_HOME=$work/data
export TILEWIN_DATADIR=$source_dir TILEWIN_NO_APP_TWEAKS=1
export TILEWIN_SAVERS=${TILEWIN_SAVERS:-$build/screensaver/savers}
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
panel_command true
animations off
output HEADLESS-1 mode --custom 1280x720@60Hz pos 0 0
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

# frames a second of that saver over 4 seconds, with that block
fps() { # saver, lines of the screensaver block
	local name=$1
	shift
	printf 'screensaver {\n%s\n}\n' "$*" > "$XDG_CONFIG_HOME/tileWin/taskbar.conf"
	rm -f "$work/frames"
	TILEWIN_SAVER_FRAMES=$work/frames "$saver" --saver "$name" > /dev/null 2>&1 &
	local pid=$!
	sleep 4
	kill -TERM $pid
	wait $pid
	awk '{ printf "%d\n", $2 / $3 }' "$work/frames" 2>/dev/null | head -n 1
}

got=$(fps matrix)
echo "matrix: ${got:-?} frames a second"
[ "${got:-0}" -ge 45 ] || fail "matrix ran at ${got:-?} frames a second on a screen of 60"
got=$(fps thunderstorm)
echo "thunderstorm: ${got:-?} frames a second"
[ "${got:-0}" -ge 40 ] || fail "thunderstorm ran at ${got:-?} frames a second on a screen of 60"
got=$(fps matrix "fps 30")
echo "matrix, fps 30: ${got:-?} frames a second"
[ "${got:-0}" -ge 25 ] && [ "${got:-99}" -le 32 ] || fail "with fps 30 matrix ran at ${got:-?}"
got=$(fps thunderstorm "fps 30")
echo "thunderstorm, fps 30: ${got:-?} frames a second"
[ "${got:-0}" -ge 25 ] && [ "${got:-99}" -le 32 ] ||
	fail "with fps 30 thunderstorm ran at ${got:-?}, slowed down by the time a frame takes"

"$msg" -s "$sock" -t get_version >/dev/null 2>&1 || fail "tileWin no longer answers"
if [ "$failures" -gt 0 ]; then
	echo "$failures check(s) failed"
	exit 1
fi
echo "all checks passed"
