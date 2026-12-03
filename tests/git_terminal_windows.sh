#!/bin/sh
# Three windows of one terminal process (xfce4-terminal's server runs them
# all): the first in repository A and the second in B, both titled the way
# Claude Code titles its terminal (after the conversation, no directory), the
# third in B too and titled with B's path, the way an idle fish does. The
# third claims both programs in B by their directory, so the old rule (the
# program no other window claims) gave the second window A's repository. The
# git widget has to show B for the second window and A for the first: the
# windows were made in the order their programs were started.
#
# usage: git_terminal_windows.sh <build dir> <source dir>
set -u

build=$1
source_dir=$2
compositor=$build/sway/tilewin
panel=$build/panel/tilewin-panel
msg=$build/swaymsg/tilewinmsg

for needed in "$compositor" "$panel" "$msg"; do
	if [ ! -x "$needed" ]; then
		echo "$needed was not built: skipping"
		exit 77
	fi
done
for needed in git grim dbus-run-session xfce4-terminal python3; do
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
sock=$work/ipc.sock
export XDG_CONFIG_HOME=$work/config XDG_STATE_HOME=$work/state
export XDG_CACHE_HOME=$work/cache XDG_DATA_HOME=$work/data
export TILEWIN_DATADIR=$source_dir TILEWIN_NO_APP_TWEAKS=1 GSETTINGS_BACKEND=memory
mkdir -p "$XDG_CONFIG_HOME/tileWin" "$XDG_STATE_HOME" "$XDG_CACHE_HOME" "$XDG_DATA_HOME"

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

# two repositories, their branches of very different lengths
for r in a:x b:a-much-longer-branch-name-for-repository-b; do
	repo=$work/${r%%:*}
	mkdir -p "$repo"
	git -C "$repo" init -q -b "${r#*:}"
	git -C "$repo" -c user.email=t@example.invalid -c user.name=T commit -q --allow-empty -m first
done

# the git widget alone on the right
sed 's/^\tright .*/\tright git/' "$source_dir/config/taskbar.conf" > "$XDG_CONFIG_HOME/tileWin/taskbar.conf"
printf '\ntheme_layout no\n' >> "$XDG_CONFIG_HOME/tileWin/taskbar.conf"
cat > "$work/tilewin.conf" <<EOF
wallpaper solid #008080
session_restore no
remember_windows no
animations off
panel_command $panel
output HEADLESS-1 mode --custom 1280x720 pos 0 0
exec sh -c 'printf %s "\$WAYLAND_DISPLAY" > $work/display'
EOF
env -u WAYLAND_DISPLAY -u DISPLAY \
	WLR_BACKENDS=headless WLR_HEADLESS_OUTPUTS=1 WLR_RENDERER=pixman WLR_LIBINPUT_NO_DEVICES=1 \
	SWAYSOCK="$sock" TILEWINSOCK="$sock" \
	"$(dirname "$0")/session.sh" "$compositor" -c "$work/tilewin.conf" > "$work/log" 2>&1 &
if ! wait_for_file 15 "$work/display"; then
	echo "the nested compositor never came up"
	tail -n 3 "$work/log"
	exit 1
fi
export WAYLAND_DISPLAY=$(cat "$work/display")

# the terminal windows: title, and the pid of their process
windows() {
	ipc -t get_tree | python3 -c '
import json, sys
def walk(n):
	for c in n.get("nodes", []) + n.get("floating_nodes", []):
		if c.get("app_id") == "xfce4-terminal":
			print(c.get("pid"), c.get("name"))
		walk(c)
walk(json.load(sys.stdin))'
}
has_title() { windows | grep -qF -- "$1"; }
# a window of the terminal's server: in a directory, a program that sets the
# title and then waits in the foreground of its terminal
open() { # <directory> <title>
	ipc exec "xfce4-terminal --working-directory=$1 -x sh -c 'printf \"\\033]0;%s\\007\" \"\$0\"; exec sleep 600' '$2'" >/dev/null
	wait_until 20 has_title "$2" || { echo "the window \"$2\" never came up"; exit 1; }
	sleep 1 # the next one started a moment later, as a person does
}
widget() { grim -g "900,690 370x28" -t ppm - 2>/dev/null | cksum; }
focus() { # <title>: focuses it and waits until the widget is still
	ipc "[title=\"$1\"] focus" >/dev/null
	sleep 4 # the widget looks at the focused window every few seconds
	wait_still 6 widget
}

open "$work/a" "Talk about one"
open "$work/b" "Talk about two"
open "$work/b" "$work/b"
if [ "$(windows | cut -d' ' -f1 | sort -u | wc -l)" != 1 ]; then
	echo "xfce4-terminal ran its windows from more than one process: skipping"
	exit 77
fi

focus "$work/b"
on_b=$(widget) # its title names B
focus "Talk about one"
on_a=$(widget)
[ "$on_a" != "$on_b" ] || fail "the widget shows the same for A as for B"
focus "Talk about two"
[ "$(widget)" = "$on_b" ] || fail "the second window, in B, does not show B's branch"
focus "Talk about one"
[ "$(widget)" = "$on_a" ] || fail "back on the first window, in A, it does not show A's branch"

ipc -t get_version >/dev/null 2>&1 || fail "tileWin no longer answers"
if [ "$failures" -gt 0 ]; then
	echo "$failures check(s) failed"
	exit 1
fi
echo "all checks passed"
