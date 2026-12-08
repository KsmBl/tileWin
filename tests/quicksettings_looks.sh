#!/bin/sh
# The quick settings (Win+A) in the look of the theme's era, not only in its
# colours: each theme draws them its own way (the Action Center of Windows 10,
# the Settings charm of 8, the Mobility Center of 7, the task pane of XP, a
# dialog for 95, GEM for the Atari, blocks for the console). In the Action Center
# a click on Night light turns it on; the Close button of the dialog closes it.
#
# Set QS_SHOTS to a folder to keep a picture of each.
set -u

build=$1
source_dir=$2
compositor=$build/sway/tilewin
msg=$build/swaymsg/tilewinmsg
panel=$build/panel/tilewin-panel
keys=$build/tests/keyboard-tool
pointer=$build/tests/pointer-tool
. "$(dirname "$0")/wait.sh"

for needed in "$compositor" "$msg" "$panel" "$keys" "$pointer"; do
	if [ ! -x "$needed" ]; then
		echo "$needed was not built: skipping"
		exit 77
	fi
done
for needed in dbus-run-session grim md5sum; do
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
sock=$XDG_RUNTIME_DIR/tw-qslooks-$$.sock
export XDG_CONFIG_HOME=$work/config XDG_STATE_HOME=$work/state
export XDG_CACHE_HOME=$work/cache XDG_DATA_HOME=$work/data
export TILEWIN_DATADIR=$source_dir TILEWIN_NO_APP_TWEAKS=1 GSETTINGS_BACKEND=memory
# a backlight and a battery of their own, so that the size is the same everywhere
export TILEWIN_SYS_BACKLIGHT=$work/backlight TILEWIN_SYS_POWER=$work/power
mkdir -p "$XDG_CONFIG_HOME/tileWin" "$XDG_STATE_HOME/tileWin" "$XDG_CACHE_HOME" \
	"$XDG_DATA_HOME" "$work/backlight/bl" "$work/power/BAT0" "$work/bin"
cp "$source_dir/config/taskbar.conf" "$XDG_CONFIG_HOME/tileWin/taskbar.conf"
echo 100 > "$work/backlight/bl/max_brightness"
echo 70 > "$work/backlight/bl/brightness"
echo Battery > "$work/power/BAT0/type"
echo 76 > "$work/power/BAT0/capacity"
echo Discharging > "$work/power/BAT0/status"
# no network, sound or radios of the computer running the tests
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
	dbus-run-session "$compositor" -c "$work/tilewin.conf" > "$work/log" 2>&1 &
if ! wait_for_file 15 "$work/display"; then
	echo "the nested compositor never came up"
	tail -n 3 "$work/log"
	exit 1
fi
export WAYLAND_DISPLAY=$(cat "$work/display")
export SWAYSOCK=$sock TILEWINSOCK=$sock
screen() { grim -t ppm - 2>/dev/null | md5sum; }
# the corner of the screen where the quick settings open, over the clock
corner() { grim -g "700,40 580x640" -t ppm - 2>/dev/null | md5sum | cut -c1-32; }
wait_still 15 screen

open_in() { # <theme>
	ipc theme "$1" >/dev/null 2>&1
	wait_still 10 screen
	empty=$(corner)
	ipc panel quicksettings >/dev/null
	wait_until 5 sh -c "[ \"\$(grim -g '700,40 580x640' -t ppm - 2>/dev/null | md5sum | cut -c1-32)\" != $empty ]" ||
		fail "the quick settings did not open in $1"
	wait_still 5 screen
}

seen=""
for theme in win11 win10 win8 win7 winxp win95 atari console; do
	open_in "$theme"
	[ -n "${QS_SHOTS:-}" ] && mkdir -p "$QS_SHOTS" && grim "$QS_SHOTS/$theme.png"
	look=$(corner)
	case " $seen " in
	*" $look "*) fail "the quick settings of $theme look as those of a theme before" ;;
	esac
	seen="$seen $look"
	"$keys" key none escape >/dev/null 2>&1
	wait_still 5 screen
done

# ---- Windows 10: a click on Night light, the first button of the second row
open_in win10
"$pointer" 1280 720 click 962 535 >/dev/null 2>&1
wait_until 5 grep -qx on "$XDG_STATE_HOME/tileWin/nightlight" ||
	fail "a click on Night light of the Action Center left it '$(cat "$XDG_STATE_HOME/tileWin/nightlight" 2>/dev/null)'"
"$keys" key none escape >/dev/null 2>&1
wait_still 5 screen

# ---- Windows 95: Close closes the dialog
open_in win95
"$pointer" 1280 720 click 1228 667 >/dev/null 2>&1
wait_until 5 sh -c "[ \"\$(grim -g '700,40 580x640' -t ppm - 2>/dev/null | md5sum | cut -c1-32)\" = $empty ]" ||
	fail "Close did not close the dialog of Windows 95"

ipc -t get_version >/dev/null 2>&1 || fail "tileWin no longer answers"
if [ "$failures" -gt 0 ]; then
	echo "$failures check(s) failed"
	exit 1
fi
echo "all checks passed"
