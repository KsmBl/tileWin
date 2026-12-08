#!/bin/sh
# The Icons of the status icons' settings: a ticked icon dragged by its handle
# above another one is saved in that order ("show" of widget status), and the
# gear of an icon opens the settings of that widget, the very ones of the
# widget on its own (widget battery { }), over the status icons' dialog.
#
# usage: settings_status_icons.sh <build dir>
set -u
. "$(dirname "$0")/wait.sh"

build=$1
compositor=$build/sway/tilewin
settings=$build/settings/tilewin-settings
tool=$build/tests/pointer-tool
msg=$build/swaymsg/tilewinmsg

for needed in "$compositor" "$settings" "$tool" "$msg"; do
	if [ ! -x "$needed" ]; then
		echo "$needed was not built: skipping"
		exit 77
	fi
done
for needed in dbus-run-session grim; do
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
cleanup() {
	pkill -f "^[^ ]*/tilewin -c $work/" 2>/dev/null
	rm -rf "$work"
}
trap cleanup EXIT INT TERM

XDG_CONFIG_HOME=$work/config
XDG_STATE_HOME=$work/state
XDG_CACHE_HOME=$work/cache
XDG_DATA_HOME=$work/data
export XDG_CONFIG_HOME XDG_STATE_HOME XDG_CACHE_HOME XDG_DATA_HOME
export TILEWIN_NO_APP_TWEAKS=1 # leaves the real desktop and home alone
mkdir -p "$XDG_CONFIG_HOME/tileWin" "$XDG_STATE_HOME" "$XDG_CACHE_HOME" "$XDG_DATA_HOME"
conf=$XDG_CONFIG_HOME/tileWin/taskbar.conf
cat > "$conf" <<EOC
theme_layout no
layout window {
	position bottom
	left start taskbar
	right status clock
}

widget battery {
	format "{capacity}%"
}
EOC

cat > "$work/tilewin.conf" <<EOC
wallpaper solid #008080
session_restore no
exec sh -c 'printf %s "\$WAYLAND_DISPLAY" > $work/display'
exec "$settings" --widget status
EOC

env -u WAYLAND_DISPLAY -u DISPLAY WLR_BACKENDS=headless WLR_HEADLESS_OUTPUTS=1 \
	SWAYSOCK="$work/tilewin.sock" TILEWINSOCK="$work/tilewin.sock" \
	"$(dirname "$0")/session.sh" "$compositor" -c "$work/tilewin.conf" > "$work/log" 2>&1 &
starter=$!

if ! wait_for_file 20 "$work/display"; then
	echo "the nested compositor never came up"
	tail -n 2 "$work/log"
	exit 1
fi
display=$(cat "$work/display")
tree() { "$msg" -s "$work/tilewin.sock" -t get_tree; }
dialog() { tree | grep -q "\"name\": \"$1 settings\""; }
screen() { WAYLAND_DISPLAY=$display grim -t ppm - | md5sum; }
if ! wait_until 60 dialog "Status icons"; then
	echo "the status icons' settings never opened"
	tail -n 5 "$work/log"
	exit 1
fi
wait_still 30 screen
if [ -n "${SHOT:-}" ]; then
	WAYLAND_DISPLAY=$display grim "$SHOT"
fi

failures=0
fail() {
	echo "FAIL: $1"
	failures=$((failures + 1))
}

# the rows of the icons: Network, Bluetooth, Volume, Battery, Brightness
: "${GRIPX:=312}" "${GEARX:=757}" "${ROW0:=277}" "${ROWH:=47}"
row() { echo $((ROW0 + ROWH * $1)); }

# Battery by its handle above Network
WAYLAND_DISPLAY=$display "$tool" 1280 720 drag "$GRIPX" "$(row 3)" "$GRIPX" "$(($(row 0) - 12))" \
	>/dev/null 2>&1
saved() { grep -q "^[[:space:]]*show battery network bluetooth volume$" "$conf"; }
wait_until 10 saved ||
	fail "dragging Battery above Network did not save that order: $(grep show "$conf")"
wait_still 10 screen

# the gear of Battery, the first row now: the battery's own settings
WAYLAND_DISPLAY=$display "$tool" 1280 720 click "$GEARX" "$(row 0)" >/dev/null 2>&1
wait_until 10 dialog "Battery" || fail "the gear of Battery did not open the battery's settings"

kill "$starter" 2>/dev/null
[ "$failures" -eq 0 ] && echo "all checks passed" || echo "$failures check(s) failed"
[ "$failures" -eq 0 ]
