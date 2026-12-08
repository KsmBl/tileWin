#!/bin/bash
# An app opened while it runs already gets the focus: a GTK 4 app that runs
# once (tests/single_app.py, as a task manager or VS Code), started again, has
# its running process present its window without a token a focused window
# asked for. In a nested tileWin (window mode), with another window focused:
#  - started again right after a key was pressed: its window takes the focus;
#  - minimized, it comes back as well;
#  - started again with nothing done for seconds (an app asking out of the
#    blue): it does not take the focus and only asks for attention.
#
# usage: activate_running.sh <build dir> <source dir>
set -u

build=$1
source_dir=$2
compositor=$build/sway/tilewin
msg=$build/swaymsg/tilewinmsg
keyboard=$build/tests/keyboard-tool

for needed in "$compositor" "$msg" "$keyboard"; do
	if [ ! -x "$needed" ]; then
		echo "$needed was not built: skipping"
		exit 77
	fi
done
for needed in dbus-daemon python3; do
	if ! command -v "$needed" >/dev/null 2>&1; then
		echo "$needed is not installed: skipping"
		exit 77
	fi
done
if ! python3 -c 'import gi; gi.require_version("Gtk", "4.0"); from gi.repository import Gtk' 2>/dev/null ||
	! python3 -c 'import gi; gi.require_version("Gtk", "3.0"); from gi.repository import Gtk' 2>/dev/null; then
	echo "GTK 3 and 4 for Python are needed: skipping"
	exit 77
fi
if [ -z "${XDG_RUNTIME_DIR:-}" ]; then
	echo "no XDG_RUNTIME_DIR: skipping"
	exit 77
fi
. "$(dirname "$0")/wait.sh"

work=$(mktemp -d)
sock=$XDG_RUNTIME_DIR/tw-activate-$$.sock
export XDG_CONFIG_HOME=$work/config XDG_STATE_HOME=$work/state
export XDG_CACHE_HOME=$work/cache XDG_DATA_HOME=$work/data
export TILEWIN_DATADIR=$source_dir TILEWIN_NO_APP_TWEAKS=1 GSETTINGS_BACKEND=memory
export SINGLE_APP_LOG=$work/single.log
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
output HEADLESS-1 mode --custom 1280x720 pos 0 0
exec sh -c 'printf %s "\$DBUS_SESSION_BUS_ADDRESS" > $work/bus; printf %s "\$WAYLAND_DISPLAY" > $work/display'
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
export DBUS_SESSION_BUS_ADDRESS=$(cat "$work/bus")
ipc mode window >/dev/null

# what the tree says of the window with that title
window() { # title, key
	ipc -t get_tree | python3 -I -c '
import json, sys
def walk(n):
    for c in n.get("nodes", []) + n.get("floating_nodes", []):
        if c.get("name") == sys.argv[1]:
            v = c.get(sys.argv[2])
            print(str(v).lower() if isinstance(v, bool) else v)
            sys.exit(0)
        walk(c)
walk(json.load(sys.stdin))' "$1" "$2"
}
focused() { [ "$(window "$1" focused)" = true ]; }
# the app started again as a terminal would start it: not by tileWin, no token
again() {
	env -u XDG_ACTIVATION_TOKEN -u DESKTOP_STARTUP_ID GDK_BACKEND=wayland \
		python3 "$source_dir/tests/single_app.py" Single >> "$work/again.log" 2>&1
}

ipc exec "GDK_BACKEND=wayland python3 $source_dir/tests/single_app.py Single" >/dev/null
wait_until 15 focused Single || { echo "the app did not come up"; cat "$work/log" | tail -5; exit 1; }
ipc exec "GDK_BACKEND=wayland python3 $source_dir/tests/menu_app.py Other" >/dev/null
wait_until 15 focused Other || { echo "the other window did not take the focus"; exit 1; }

# nothing done for seconds: it only asks for attention
sleep 5
again
sleep 2
focused Other || fail "an app asking out of the blue took the focus"
[ "$(window Single urgent)" = true ] || fail "an app asking out of the blue does not ask for attention"

# a key pressed (in the other window), then the app opened again: it comes forward
ipc '[title="^Other$"] focus' >/dev/null
"$keyboard" key none escape >/dev/null 2>&1
again
wait_until 5 focused Single || fail "the app opened again after a key press did not take the focus"

# minimized: it comes back
ipc '[title="^Single$"] minimize enable' >/dev/null
ipc '[title="^Other$"] focus' >/dev/null
sleep 5
"$keyboard" key none escape >/dev/null 2>&1
again
wait_until 5 focused Single || fail "the minimized app opened again did not take the focus"
[ "$(window Single minimized)" = true ] && fail "the minimized app opened again stayed minimized"

ipc -t get_version >/dev/null 2>&1 || fail "tileWin no longer answers"
if [ "$failures" -gt 0 ]; then
	cat "$work/again.log"
	echo "$failures check(s) failed"
	exit 1
fi
echo "all checks passed"
