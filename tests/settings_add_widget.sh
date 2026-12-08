#!/bin/sh
# Add widget on the Desktop page of the settings: the widgets are sorted by
# their titles, and the search field, which has the focus when it opens, finds
# them by the words typed; Enter adds the first one found. With nothing found
# Enter makes a code widget named after what was typed instead: its file is
# written from the template (with that title) into ~/.config/tileWin/widgets,
# opened in the editor and placed on the desktop; the template compiles. Open
# widgets folder, at the end of the menu, opens the folder.
#
# usage: settings_add_widget.sh <build dir> <source dir>
set -u

build=$1
source_dir=$2
compositor=$build/sway/tilewin
msg=$build/swaymsg/tilewinmsg
settings=$build/settings/tilewin-settings
pointer=$build/tests/pointer-tool
keyboard=$build/tests/keyboard-tool

for needed in "$compositor" "$msg" "$settings" "$pointer" "$keyboard"; do
	if [ ! -x "$needed" ]; then
		echo "$needed was not built: skipping"
		exit 77
	fi
done
for needed in grim cc pkg-config; do
	if ! command -v "$needed" >/dev/null 2>&1; then
		echo "$needed is not installed: skipping"
		exit 77
	fi
done
if [ -z "${XDG_RUNTIME_DIR:-}" ]; then
	echo "no XDG_RUNTIME_DIR: skipping"
	exit 77
fi
. "$(dirname "$0")/wait.sh"

work=$(mktemp -d)
sock=$work/tilewin.sock
export XDG_CONFIG_HOME=$work/config XDG_STATE_HOME=$work/state
export XDG_CACHE_HOME=$work/cache XDG_DATA_HOME=$work/data
export TILEWIN_DATADIR=$source_dir TILEWIN_NO_APP_TWEAKS=1 TILEWIN_NO_AGENT_SCAN=1 GSETTINGS_BACKEND=memory
export GIO_USE_VFS=local TILEWIN_OPENED=$work/opened
mkdir -p "$XDG_CONFIG_HOME/tileWin" "$XDG_STATE_HOME" "$XDG_CACHE_HOME" "$XDG_DATA_HOME"
conf=$XDG_CONFIG_HOME/tileWin/taskbar.conf
printf 'desktop_widgets {\n}\n' > "$conf"

failures=0
fail() {
	echo "FAIL: $1"
	failures=$((failures + 1))
}
ipc() { "$msg" -s "$sock" "$@"; }
cleanup() {
	ipc exit >/dev/null 2>&1
	wait_until 5 sh -c "! pgrep -f '^[^ ]*/tilewin -c $work/' >/dev/null"
	rm -rf "$work"
}
trap cleanup EXIT
trap 'exit 1' INT TERM

cat > "$work/tilewin.conf" <<EOF
wallpaper solid #204070
session_restore no
panel_command true
output * mode --custom 1280x1600
for_window [app_id="org.tilewin.Settings"] fullscreen enable
exec sh -c 'printf %s "\$WAYLAND_DISPLAY" > $work/display'
exec "$settings" --page=desktop
EOF
env -u WAYLAND_DISPLAY -u DISPLAY WLR_BACKENDS=headless WLR_HEADLESS_OUTPUTS=1 \
	WLR_RENDERER=pixman WLR_LIBINPUT_NO_DEVICES=1 SWAYSOCK="$sock" TILEWINSOCK="$sock" \
	"$(dirname "$0")/session.sh" "$compositor" -c "$work/tilewin.conf" > "$work/log" 2>&1 &
if ! wait_for_file 15 "$work/display"; then
	echo "the nested compositor never came up"
	tail -n 3 "$work/log"
	exit 1
fi
export WAYLAND_DISPLAY=$(cat "$work/display")
wait_until 20 sh -c "'$msg' -s '$sock' -t get_tree | grep -q '\"app_id\": \"org.tilewin.Settings\"'" ||
	fail "the settings never came up"
screen() { grim "$work/shot.png" 2>/dev/null && md5sum < "$work/shot.png"; }
wait_still 15 screen
click() { "$pointer" 1280 1600 click "$1" "$2" >/dev/null 2>&1; }
type_text() { "$keyboard" text "$1" >/dev/null 2>&1; }
key() { "$keyboard" key none "$1" >/dev/null 2>&1; }
placed() { sed -n '/^desktop_widgets {/,/^}/p' "$conf" | sed -n 's/^\t\([^ \t{}]*\) {.*/\1/p' | tr '\n' ' '; }
[ -n "${SHOTS:-}" ] && cp "$work/shot.png" "$SHOTS/page.png"

open_menu() {
	click "$ADD_X" "$ADD_Y"
	sleep 1
	wait_still 5 screen
}
ADD_X=1165 ADD_Y=620
open_menu
[ -n "${SHOTS:-}" ] && cp "$work/shot.png" "$SHOTS/menu.png"
# the search field has the focus: typing "space" finds Disk space, Enter adds it
type_text space
wait_still 5 screen
[ -n "${SHOTS:-}" ] && cp "$work/shot.png" "$SHOTS/search.png"
key return
wait_until 5 sh -c "sed -n '/^desktop_widgets {/,/^}/p' '$conf' | grep -q '^	storage'" ||
	fail "Enter after typing space did not add Disk space: $(placed)"
[ -e "$XDG_CONFIG_HOME/tileWin/widgets" ] && fail "a code widget was made though a widget was found"
wait_still 10 screen
[ -n "${SHOTS:-}" ] && cp "$work/shot.png" "$SHOTS/added.png"

# nothing found: Enter makes a code widget of that title
ADD_Y=677 # under the row of Disk space
open_menu
type_text weather
key space
type_text station
wait_still 5 screen
[ -n "${SHOTS:-}" ] && cp "$work/shot.png" "$SHOTS/new.png"
key return
file=$XDG_CONFIG_HOME/tileWin/widgets/weather-station.c
wait_for_file 5 "$file" || fail "no weather-station.c was written"
grep -q '@title weather station' "$file" 2>/dev/null || fail "the new widget is not titled weather station"
grep -qx "$file" "$work/opened" 2>/dev/null || fail "the new widget was not opened: $(cat "$work/opened" 2>/dev/null)"
wait_until 5 sh -c "sed -n '/^desktop_widgets {/,/^}/p' '$conf' | grep -q 'code:weather-station'" ||
	fail "the new widget was not placed on the desktop: $(placed)"
[ -f "$XDG_CONFIG_HOME/tileWin/widgets/moon.c" ] || fail "the folder was not made with the examples"
cflags=$(pkg-config --cflags cairo)
# shellcheck disable=SC2086
cc -std=gnu17 -fsyntax-only -Wall -Werror -I"$source_dir/widgets" $cflags "$file" 2> "$work/cc" ||
	fail "the template does not compile: $(head -n 3 "$work/cc")"

# Open widgets folder, at the end of the menu
wait_still 10 screen
: > "$work/opened"
ADD_Y=734 # under the rows of Disk space and the new widget
open_menu
[ -n "${SHOTS:-}" ] && cp "$work/shot.png" "$SHOTS/folder.png"
click 920 1322 # Open widgets folder
wait_until 5 sh -c "grep -qx '$XDG_CONFIG_HOME/tileWin/widgets' '$work/opened'" ||
	fail "Open widgets folder did not open the folder: $(cat "$work/opened")"

pgrep -f "$settings" >/dev/null || fail "the settings are no longer running"
[ "$failures" -eq 0 ] && echo "all checks passed" || echo "$failures check(s) failed"
[ "$failures" -eq 0 ]
