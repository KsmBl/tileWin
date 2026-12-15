#!/bin/sh
# "Use the tileWin window bar" in the right-click menu of a taskbar button, in a
# nested tileWin with the taskbar, for an app that draws its own title bar (a
# GTK window with a header bar, csd_app.py):
#  - the menu offers it for that app, and not for one that leaves its frame to tileWin;
#  - clicked, the window gets tileWin's frame, the app goes on the list in
#    ~/.config/tileWin/window-bar, and a window of the app opened after gets it too;
#  - clicked again (now ticked), the app's own frame comes back and the list is empty.
#
# usage: window_bar.sh <build dir> <source dir>
set -u

build=$1
source_dir=$2
compositor=$build/sway/tilewin
msg=$build/swaymsg/tilewinmsg
panel=$build/panel/tilewin-panel
pointer=$build/tests/pointer-tool
app=$source_dir/tests/csd_app.py

for needed in "$compositor" "$msg" "$panel" "$pointer"; do
	if [ ! -x "$needed" ]; then
		echo "$needed was not built: skipping"
		exit 77
	fi
done
for needed in dbus-run-session xfce4-terminal python3 grim tesseract; do
	if ! command -v "$needed" >/dev/null 2>&1; then
		echo "$needed is not installed: skipping"
		exit 77
	fi
done
if ! python3 -c 'import gi; gi.require_version("Gtk", "3.0"); from gi.repository import Gtk; import PIL' 2>/dev/null; then
	echo "GTK 3 for Python or PIL is not installed: skipping"
	exit 77
fi
if [ -z "${XDG_RUNTIME_DIR:-}" ]; then
	echo "no XDG_RUNTIME_DIR: skipping"
	exit 77
fi

work=$(mktemp -d)
sock=$XDG_RUNTIME_DIR/tw-windowbar-$$.sock
export XDG_CONFIG_HOME=$work/config XDG_STATE_HOME=$work/state
export XDG_CACHE_HOME=$work/cache XDG_DATA_HOME=$work/data
export TILEWIN_DATADIR=$source_dir TILEWIN_NO_APP_TWEAKS=1 GSETTINGS_BACKEND=memory
mkdir -p "$XDG_CONFIG_HOME/tileWin" "$XDG_STATE_HOME" "$XDG_CACHE_HOME" "$XDG_DATA_HOME"
list=$XDG_CONFIG_HOME/tileWin/window-bar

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
wallpaper solid #008080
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

attempt=0
while [ ! -s "$work/display" ] && [ $attempt -lt 60 ]; do
	sleep 0.2
	attempt=$((attempt + 1))
done
if [ ! -s "$work/display" ]; then
	echo "the nested compositor never came up"
	tail -n 3 "$work/log"
	exit 1
fi
export WAYLAND_DISPLAY=$(cat "$work/display")
ipc() { "$msg" -s "$sock" "$@"; }
sleep 2

# id, border, client_decorations, tilewin_window_bar of the window titled $1
window() {
	ipc -t get_tree | python3 -c '
import json, sys
def walk(n):
	for c in n.get("nodes", []) + n.get("floating_nodes", []):
		if c.get("name") == sys.argv[1] and c.get("pid"):
			print(c["id"], c.get("border"), str(c.get("client_decorations")).lower(),
				str(c.get("tilewin_window_bar")).lower())
		walk(c)
walk(json.load(sys.stdin))' "$1" | head -n 1
}
wait_window() {
	for _ in $(seq 1 30); do
		[ -n "$(window "$1")" ] && return 0
		sleep 0.3
	done
	return 1
}
# the words of the menu read off the screen, each with where its middle is
words() {
	grim "$work/shot.png" 2>/dev/null
	python3 - "$work/shot.png" <<'PY'
import subprocess, sys
from PIL import Image, ImageOps, ImageStat
path = sys.argv[1]
im = Image.open(path).convert("L")
if ImageStat.Stat(im).mean[0] < 128:
    im = ImageOps.invert(im)
im = ImageOps.autocontrast(im)
im = im.resize((im.width * 2, im.height * 2), Image.LANCZOS)
im.save(path + ".ocr.png")
tsv = subprocess.run(["tesseract", path + ".ocr.png", "-", "--psm", "11", "tsv"],
    capture_output=True, text=True).stdout
for line in tsv.splitlines()[1:]:
    f = line.split("\t")
    if len(f) == 12 and f[11].strip():
        print(f[11].strip(), (int(f[6]) + int(f[8]) // 2) // 2, (int(f[7]) + int(f[9]) // 2) // 2)
PY
}
# opens the window menu of window $1 and prints where "window bar" is, if at all
menu_item() {
	ipc panel window_menu "$1" 600 400 >/dev/null
	sleep 1
	words > "$work/seen"
	# "Use the tileWin window bar": the word "bar" right of "window"
	python3 - "$work/seen" <<'PY'
import sys
words = [l.split() for l in open(sys.argv[1]) if len(l.split()) == 3]
for i, w in enumerate(words[:-1]):
    if w[0].lower() == "window" and words[i + 1][0].lower() == "bar":
        print(w[1], w[2]); break
PY
}
close_menu() {
	"$pointer" 1280 720 move 1200 100 wait 200 click 1200 100 >/dev/null 2>&1
	sleep 0.5
}

# a window that leaves its frame to tileWin: no such item
ipc exec "xfce4-terminal --disable-server -T Plain" >/dev/null
wait_window Plain || fail "the terminal did not open"
set -- $(window Plain)
[ "${3:-}" = false ] || fail "the terminal is said to draw its own frame: $*"
[ -z "$(menu_item "$1")" ] || fail "the menu of a window with tileWin's frame offers the tileWin window bar"
close_menu

# an app with a header bar of its own
ipc exec "python3 $app Headerbar" >/dev/null
wait_window Headerbar || { fail "the app with a header bar did not open"; exit 1; }
sleep 1
set -- $(window Headerbar)
id=$1
echo "the app drawing its own title bar: border $2, client_decorations $3, tilewin_window_bar $4"
[ "$2" = csd ] && [ "$3" = true ] && [ "$4" = false ] ||
	fail "the app with a header bar is not seen drawing its own frame: $*"
at=$(menu_item "$id")
if [ -z "$at" ]; then
	fail "the menu does not offer the tileWin window bar: $(cut -d' ' -f1 "$work/seen" | tr '\n' ' ')"
	close_menu
	ipc "[con_id=$id] window_bar toggle" >/dev/null # the rest is tested all the same
else
	"$pointer" 1280 720 move $at wait 300 click $at >/dev/null 2>&1
fi
sleep 1
set -- $(window Headerbar)
echo "after it was clicked: border $2, tilewin_window_bar $4"
[ "$2" != csd ] && [ "$2" != none ] || fail "the window did not get tileWin's frame (border $2)"
[ "$4" = true ] || fail "the window is not said to have tileWin's bar"
grep -qx "csd_app.py" "$list" 2>/dev/null ||
	fail "the app is not on the list: $(cat "$list" 2>/dev/null)"
echo "the list: $(grep -v '^#' "$list" 2>/dev/null | tr '\n' ' ')"

# another window of the app gets tileWin's frame from the start
ipc exec "python3 $app Second" >/dev/null
wait_window Second || fail "the second window did not open"
sleep 1
set -- $(window Second)
[ "${2:-}" != csd ] && [ "${4:-}" = true ] ||
	fail "a window of the app opened after did not get tileWin's frame: $*"

# ticked now; clicked again the app draws its own again
at=$(menu_item "$id")
if [ -z "$at" ]; then
	fail "the menu no longer offers the tileWin window bar once it is used"
	close_menu
	ipc "[con_id=$id] window_bar toggle" >/dev/null
else
	"$pointer" 1280 720 move $at wait 300 click $at >/dev/null 2>&1
fi
sleep 1
set -- $(window Headerbar)
[ "$2" = csd ] && [ "$4" = false ] || fail "the app's own frame did not come back: $*"
set -- $(window Second)
[ "${2:-}" = csd ] || fail "the second window did not get its own frame back: $*"
[ -z "$(grep -v '^#' "$list" 2>/dev/null)" ] || fail "the app stayed on the list"

if [ "$failures" -gt 0 ]; then
	echo "$failures check(s) failed"
	exit 1
fi
echo "the tileWin window bar is offered for an app with its own and follows the menu"
exit 0
