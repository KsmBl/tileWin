#!/bin/sh
# The status icons widget: network, Bluetooth, volume, battery and brightness in
# one, the ones of "show" in its order; "popup one" opens quick settings for a
# click on any of them, "popup each" the icon's own flyout. Here a battery and a
# backlight of the test's own (the other three have nothing to show here).
#
# usage: status_widget.sh <build dir> <source dir>
set -u

build=$1
source_dir=$2
compositor=$build/sway/tilewin
msg=$build/swaymsg/tilewinmsg
panel=$build/panel/tilewin-panel
pointer=$build/tests/pointer-tool
keys=$build/tests/keyboard-tool
. "$(dirname "$0")/wait.sh"

for needed in "$compositor" "$msg" "$panel" "$pointer" "$keys"; do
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
if [ -z "${XDG_RUNTIME_DIR:-}" ]; then
	echo "no XDG_RUNTIME_DIR: skipping"
	exit 77
fi

work=$(mktemp -d)
sock=$XDG_RUNTIME_DIR/tw-status-$$.sock
export XDG_CONFIG_HOME=$work/config XDG_STATE_HOME=$work/state
export XDG_CACHE_HOME=$work/cache XDG_DATA_HOME=$work/data
export TILEWIN_DATADIR=$source_dir TILEWIN_NO_APP_TWEAKS=1 GSETTINGS_BACKEND=memory
export TILEWIN_SYS_BACKLIGHT=$work/backlight TILEWIN_SYS_POWER=$work/power
mkdir -p "$XDG_CONFIG_HOME/tileWin" "$XDG_STATE_HOME/tileWin" "$XDG_CACHE_HOME" \
	"$XDG_DATA_HOME" "$work/backlight/bl" "$work/power/BAT0" "$work/bin"
echo 100 > "$work/backlight/bl/max_brightness"
echo 70 > "$work/backlight/bl/brightness"
echo Battery > "$work/power/BAT0/type"
echo 76 > "$work/power/BAT0/capacity"
echo Discharging > "$work/power/BAT0/status"
for tool in nmcli pactl rfkill bluetoothctl; do
	printf '#!/bin/sh\nexit 1\n' > "$work/bin/$tool"
	chmod +x "$work/bin/$tool"
done
export PATH=$work/bin:$PATH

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

# the taskbar: the status icons, a spacer, nothing else that changes
conf() { # <show> <popup>
	cat > "$XDG_CONFIG_HOME/tileWin/taskbar.conf" <<EOC
layout window {
	position bottom
	height 40
	left start
	right $3
}
widget status {
	show $1
	popup $2
}
EOC
}
conf "battery brightness" one "status"

cat > "$work/tilewin.conf" <<EOC
wallpaper solid #204070
session_restore no
remember_windows no
animations off
panel_command $panel --debug 2>>$work/panel.log
output HEADLESS-1 mode --custom 1280x720 pos 0 0
exec sh -c 'printf %s "\$WAYLAND_DISPLAY" > $work/display'
EOC

env -u WAYLAND_DISPLAY -u DISPLAY \
	WLR_BACKENDS=headless WLR_HEADLESS_OUTPUTS=1 WLR_RENDERER=pixman \
	WLR_LIBINPUT_NO_DEVICES=1 SWAYSOCK="$sock" TILEWINSOCK="$sock" \
	dbus-run-session "$compositor" -c "$work/tilewin.conf" > "$work/log" 2>&1 &
if ! wait_for_file 15 "$work/display"; then
	echo "the nested compositor never came up"
	tail -n 3 "$work/log"
	exit 1
fi
export WAYLAND_DISPLAY=$(cat "$work/display")
export SWAYSOCK=$sock TILEWINSOCK=$sock
screen() { grim -t ppm - 2>/dev/null | md5sum; }
loads() { grep -c 'Reloading panel config and theme' "$work/panel.log" 2>/dev/null; }
more_loads() { [ "$(loads)" -gt "$1" ]; }
wait_still 20 screen
# loads the config again: <show> <popup> <right section>
again() {
	_loads=$(loads)
	conf "$@"
	ipc panel reload >/dev/null
	wait_until 10 more_loads "$_loads" || fail "the taskbar did not load its config again"
	wait_still 10 screen
}

# the columns of the taskbar where two pictures differ, as "first last", or nothing
span() { # <a.ppm> <b.ppm> <top> <bottom>
	python3 -I - "$@" <<'PY'
import sys
def load(path):
    data = open(path, 'rb').read()
    fields, pos = [], 0
    while len(fields) < 4:
        while data[pos:pos + 1].isspace():
            pos += 1
        start = pos
        while not data[pos:pos + 1].isspace():
            pos += 1
        fields.append(data[start:pos])
    return int(fields[1]), data[pos + 1:]
w, a = load(sys.argv[1])
_, b = load(sys.argv[2])
top, bottom = int(sys.argv[3]), int(sys.argv[4])
cols = [x for x in range(w) if any(a[(y * w + x) * 3:(y * w + x) * 3 + 3] !=
    b[(y * w + x) * 3:(y * w + x) * 3 + 3] for y in range(top, bottom))]
if cols:
    print(cols[0], cols[-1])
PY
}

# ---- the icons of "show", in its order
grim -t ppm "$work/both.ppm"
again "battery brightness" one ""
grim -t ppm "$work/none.ppm"
set -- $(span "$work/both.ppm" "$work/none.ppm" 682 718)
[ $# = 2 ] || fail "the status icons drew nothing on the taskbar"
first=${1:-0}
last=${2:-0}
width=$((last - first))
again "battery" one "status"
grim -t ppm "$work/battery.ppm"
set -- $(span "$work/battery.ppm" "$work/none.ppm" 682 718)
[ $# = 2 ] && [ $(($2 - $1)) -lt "$width" ] ||
	fail "the battery alone is not narrower than the battery and the brightness"
battery_x=$(((${1:-0} + ${2:-0}) / 2))
again "brightness battery" one "status"
grim -t ppm "$work/swapped.ppm"
cmp -s "$work/both.ppm" "$work/swapped.ppm" && fail "the order of show changes nothing"
again "battery battery nothing" one "status"
grim -t ppm "$work/twice.ppm"
cmp -s "$work/battery.ppm" "$work/twice.ppm" ||
	fail "an icon named twice, or one there is not, changed what shows"

# ---- a click on the battery: quick settings (one) or the power flyout (each)
# the width of what opened over the desktop
opened() { # <name>
	grim -t ppm "$work/$1.ppm"
	set -- $(span "$work/$1.ppm" "$work/battery.ppm" 0 670)
	[ $# = 2 ] && echo $(($2 - $1)) || echo 0
}
click_battery() {
	"$pointer" 1280 720 click "$battery_x" 700 >/dev/null 2>&1
	wait_still 10 screen
}
again "battery" one "status"
click_battery
one=$(opened one)
"$keys" key none escape >/dev/null 2>&1
wait_still 10 screen
again "battery" each "status"
click_battery
each=$(opened each)
"$keys" key none escape >/dev/null 2>&1
[ "$one" -gt 100 ] || fail "a click with popup one opened nothing ($one px wide)"
[ "$each" -gt 100 ] || fail "a click with popup each opened nothing ($each px wide)"
[ "$one" != "$each" ] ||
	fail "popup one and popup each opened the same popup ($one px wide)"

# ---- Windows 11 brings the status icons at the bottom right: a layout of the
# user's own with the icons one by one adds none of them a second time
user() { # <right section>
	_loads=$(loads)
	printf 'layout window {\n\tposition bottom\n\tright %s\n}\n' "$1" \
		> "$XDG_CONFIG_HOME/tileWin/taskbar.conf"
	ipc panel reload >/dev/null
	wait_until 10 more_loads "$_loads" || fail "the taskbar did not load its config again"
	wait_still 10 screen
}
ipc mode window >/dev/null 2>&1
ipc theme win11 >/dev/null 2>&1
user "clock"
grim -g "700,672 440x48" -t ppm "$work/w11.ppm"
user "volume network battery clock"
grim -g "700,672 440x48" -t ppm "$work/w11-own.ppm"
cmp -s "$work/w11.ppm" "$work/w11-own.ppm" ||
	fail "Windows 11: the volume, network and battery of the user's layout show twice"

ipc -t get_version >/dev/null 2>&1 || fail "tileWin no longer answers"
if [ "$failures" -gt 0 ]; then
	echo "$failures check(s) failed"
	exit 1
fi
echo "all checks passed"
