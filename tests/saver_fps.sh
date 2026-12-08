#!/bin/bash
# The frame rate and the power of tilewin-screensaver in a nested tileWin whose
# screen shows 60 frames a second, with stand-ins of the power supplies, the
# backlight and the kinds of cores:
#  - on a computer without a battery: one frame for each the screen shows (it
#    used to wait 33 ms after drawing each, so it ran at 30 at best and slower
#    the longer a frame took), with "fps 30" about 30, also for a saver that
#    takes a while to draw a frame; fps_battery and dim_battery do nothing;
#  - on battery: 30 by default (fps_battery), dim_battery dims the backlight
#    while it runs and brings it back after, and plugging in while it runs
#    brings it back at once; a saver killed while it dimmed leaves it to the
#    next one, which brings it back;
#  - cores_battery efficiency runs it on the efficiency cores only.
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
# a desktop to begin with: mains power, no battery; a backlight of 1000 and
# two kinds of cores, 0 the performance one and 1 the efficiency one
power=$work/power light=$work/backlight cpus=$work/cpu
mkdir -p "$power/AC" "$light/panel" "$cpus/cpu_core" "$cpus/cpu_atom"
echo Mains > "$power/AC/type"
echo 1 > "$power/AC/online"
echo 1000 > "$light/panel/max_brightness"
echo 800 > "$light/panel/brightness"
echo 0 > "$cpus/cpu_core/cpus"
echo 1 > "$cpus/cpu_atom/cpus"
export TILEWIN_SYS_POWER=$power TILEWIN_SYS_BACKLIGHT=$light TILEWIN_SYS_CPU=$cpus
battery() { # charging|discharging: a laptop on mains or on battery
	mkdir -p "$power/BAT0"
	echo Battery > "$power/BAT0/type"
	echo 60 > "$power/BAT0/capacity"
	if [ "$1" = discharging ]; then
		echo Discharging > "$power/BAT0/status"
		echo 0 > "$power/AC/online"
	else
		echo Charging > "$power/BAT0/status"
		echo 1 > "$power/AC/online"
	fi
}
brightness() { cat "$light/panel/brightness"; }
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
	{ echo 'screensaver {'; [ $# -gt 0 ] && printf '%s\n' "$@"; echo '}'; } > "$XDG_CONFIG_HOME/tileWin/taskbar.conf"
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

# a desktop: the battery's settings do nothing
got=$(fps matrix "fps_battery 15" "dim_battery 50")
[ "${got:-0}" -ge 45 ] || fail "without a battery fps_battery held it at ${got:-?}"
[ "$(brightness)" = 800 ] || fail "without a battery dim_battery dimmed the screen"

# on battery: 30 by default, and the screen dimmed while it runs
battery discharging
start() { # lines of the block: a saver that runs until stopped
	{ echo 'screensaver {'; [ $# -gt 0 ] && printf '%s\n' "$@"; echo '}'; } > "$XDG_CONFIG_HOME/tileWin/taskbar.conf"
	rm -f "$work/frames"
	TILEWIN_SAVER_FRAMES=$work/frames "$saver" --saver matrix > /dev/null 2>&1 &
	running=$!
}
got=$(fps matrix)
echo "matrix on battery: ${got:-?} frames a second"
[ "${got:-0}" -ge 25 ] && [ "${got:-99}" -le 32 ] || fail "on battery it ran at ${got:-?}, not 30"
start "dim_battery 50" "cores_battery efficiency"
wait_until 5 sh -c "[ \"\$(cat '$light/panel/brightness')\" = 400 ]" ||
	fail "on battery dim_battery 50 did not dim the screen to half ($(brightness))"
allowed=$(sed -n 's/^Cpus_allowed_list:[[:space:]]*//p' "/proc/$running/status")
[ "$allowed" = 1 ] || fail "cores_battery efficiency: it runs on cores $allowed, not 1"
# plugged in while it runs: back up, and on any core again
battery charging
wait_until 8 sh -c "[ \"\$(cat '$light/panel/brightness')\" = 800 ]" ||
	fail "plugged in while it ran, the screen stayed dimmed ($(brightness))"
battery discharging
wait_until 8 sh -c "[ \"\$(cat '$light/panel/brightness')\" = 400 ]" ||
	fail "unplugged while it ran, the screen was not dimmed again ($(brightness))"
kill -TERM $running
wait $running
[ "$(brightness)" = 800 ] || fail "the screen stayed dimmed after the saver ended ($(brightness))"

# killed while it dimmed: the next one brings it back
start "dim_battery 50"
wait_until 5 sh -c "[ \"\$(cat '$light/panel/brightness')\" = 400 ]"
kill -KILL $running
wait $running 2>/dev/null
battery charging
start "dim_battery 50"
sleep 1
kill -TERM $running
wait $running
[ "$(brightness)" = 800 ] || fail "a saver killed while dimming left the screen dimmed ($(brightness))"

"$msg" -s "$sock" -t get_version >/dev/null 2>&1 || fail "tileWin no longer answers"
if [ "$failures" -gt 0 ]; then
	echo "$failures check(s) failed"
	exit 1
fi
echo "all checks passed"
