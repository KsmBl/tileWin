#!/bin/bash
# Code widgets (panel/widgets/code.c): C files of ~/.config/tileWin/widgets that
# the taskbar compiles and loads. In a nested tileWin whose taskbar has
# code:probe on it and code:probe:2 and one more code:probe on the desktop,
# probe.c filling its box with one color:
#  - compiled when the taskbar starts, it shows on the taskbar and the desktop;
#  - saved again (as editors do, a new file moved over it), the new build takes
#    over both at once;
#  - one that does not compile keeps the build before it and says why in
#    probe.errors;
#  - one that crashes the taskbar is marked so, and the taskbar started again
#    does not load it again; saved again, it is;
#  - one written for api 1 of tilewin-widget.h still loads;
#  - its own entries head its right-click menu on the desktop and the taskbar, and
#    the one chosen reaches menu_chosen of the widget clicked, not of another of
#    the same name;
#  - deleted, it is gone from the taskbar;
#  - the two examples compile.
#
# usage: code_widget.sh <build dir> <source dir>
set -u

build=$1
source_dir=$2
compositor=$build/sway/tilewin
msg=$build/swaymsg/tilewinmsg
panel=$build/panel/tilewin-panel

for needed in "$compositor" "$msg" "$panel"; do
	if [ ! -x "$needed" ]; then
		echo "$needed was not built: skipping"
		exit 77
	fi
done
for needed in grim python3 "${CC:-cc}"; do
	if ! command -v "$needed" >/dev/null 2>&1; then
		echo "$needed is not installed: skipping"
		exit 77
	fi
done
if ! pkg-config --exists cairo 2>/dev/null; then
	echo "no cairo to build with: skipping"
	exit 77
fi
if [ -z "${XDG_RUNTIME_DIR:-}" ]; then
	echo "no XDG_RUNTIME_DIR: skipping"
	exit 77
fi
. "$(dirname "$0")/wait.sh"

work=$(mktemp -d)
sock=$XDG_RUNTIME_DIR/tw-codew-$$.sock
export XDG_CONFIG_HOME=$work/config XDG_STATE_HOME=$work/state
export XDG_CACHE_HOME=$work/cache XDG_DATA_HOME=$work/data
export TILEWIN_DATADIR=$source_dir TILEWIN_NO_APP_TWEAKS=1 GSETTINGS_BACKEND=memory
export PROBE_DIR=$work/runs
folder=$XDG_CONFIG_HOME/tileWin/widgets
cache=$XDG_CACHE_HOME/tileWin/widgets
mkdir -p "$XDG_CONFIG_HOME/tileWin" "$XDG_STATE_HOME" "$XDG_CACHE_HOME" "$XDG_DATA_HOME" \
	"$PROBE_DIR" "$folder" "$work/Desktop"
printf 'XDG_DESKTOP_DIR="%s/Desktop"\n' "$work" > "$XDG_CONFIG_HOME/user-dirs.dirs"

pointer=$build/tests/pointer-tool
keyboard=$build/tests/keyboard-tool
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

# a widget that fills its box with one color, says which version of it started,
# and with CRASH set, crashes the taskbar when it is drawn
probe_source() { # <version> <r> <g> <b> [extra code in draw]
	cat <<EOC
#include <stdio.h>
#include <stdlib.h>
#include <tilewin-widget.h>
static void init(struct tw_widget *w, void *state) {
	char path[512];
	snprintf(path, sizeof(path), "%s/%s-$1", getenv("PROBE_DIR"), tw_widget_name(w));
	FILE *f = fopen(path, "w");
	if (f) {
		fclose(f);
	}
}
static int width(struct tw_widget *w, void *state, int height) {
	return 60;
}
static void draw(struct tw_widget *w, void *state, cairo_t *cr, double width, double height) {
	${5:-}
	cairo_set_source_rgb(cr, $2, $3, $4);
	cairo_paint(cr);
}
TW_WIDGET_CLASS = {
	.api = TW_WIDGET_API,
	.init = init,
	.width = width,
	.draw = draw,
};
EOC
}
save() { # as probe_source; saved as many editors save: a new file moved over the old one
	probe_source "$@" > "$folder/.probe.c.tmp" && mv -f "$folder/.probe.c.tmp" "$folder/probe.c"
}
save 1 1 0 1 # magenta

conf=$XDG_CONFIG_HOME/tileWin/taskbar.conf
sed 's/^\tright .*/\tright code:probe clock/' "$source_dir/config/taskbar.conf" > "$conf"
cat >> "$conf" <<EOF
theme_layout no

desktop_widgets {
	code:probe:2 { column 0; row 0 }
	code:probe { column 6; row 0; where desk }
}
EOF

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
	"$(dirname "$0")/session.sh" "$compositor" -c "$work/tilewin.conf" > "$work/log" 2>&1 &
if ! wait_for_file 12 "$work/display"; then
	echo "the nested compositor never came up"
	tail -n 3 "$work/log"
	exit 1
fi
export WAYLAND_DISPLAY=$(cat "$work/display")

# how many pixels of that color there are on the taskbar and in the desktop's top left
count() { # <where: bar|desk> <r> <g> <b>
	case $1 in
	bar) geometry="0,660 1280x60" ;;
	desk) geometry="0,0 400x300" ;;
	esac
	grim -g "$geometry" -t ppm - 2>/dev/null | python3 -I -c '
import sys
data = sys.stdin.buffer.read()
fields, pos = [], 0
while len(fields) < 4:
    while data[pos:pos + 1].isspace():
        pos += 1
    start = pos
    while not data[pos:pos + 1].isspace():
        pos += 1
    fields.append(data[start:pos])
px = data[pos + 1:]
want = bytes(int(v) for v in sys.argv[1:4])
print(sum(1 for i in range(0, len(px) - 2, 3) if px[i:i + 3] == want))' "$2" "$3" "$4"
}
shows() { [ "$(count "$@")" -gt 200 ]; }
none() { [ "$(count "$@")" -eq 0 ]; }

# compiled at the start, on the taskbar and the desktop
wait_until 30 test -e "$cache/probe.so" || fail "the widget was not compiled at the start"
wait_until 15 shows bar 255 0 255 || fail "the widget is not on the taskbar"
wait_until 5 shows desk 255 0 255 || fail "the widget is not on the desktop"
[ -e "$PROBE_DIR/probe-1" ] && [ -e "$PROBE_DIR/probe:2-1" ] ||
	fail "the two placed widgets were not started each ($(ls "$PROBE_DIR"))"

# saved again: the new build takes over both
save 2 0 1 0 # green
wait_until 30 shows bar 0 255 0 || fail "the new build did not take over the taskbar's widget"
wait_until 5 shows desk 0 255 0 || fail "the new build did not take over the desktop's widget"
none bar 255 0 255 || fail "the old build is still drawn"
[ -e "$PROBE_DIR/probe-2" ] || fail "the new build's widget was not started"

# broken: the build before stays
save 3 0 0 1 'this is not C;'
wait_until 30 test -s "$cache/probe.errors" || fail "the broken source left no errors"
grep -q error "$cache/probe.errors" 2>/dev/null || fail "the errors do not say what is wrong"
sleep 1
shows bar 0 255 0 || fail "the broken source took away the build before it"

# crashing: marked, and not loaded again by the taskbar started anew
save 4 0 0 1 'abort();'
wait_until 30 test -e "$cache/probe.crashed" || fail "the crash was not marked"
sleep 4 # the compositor starts the taskbar again
pgrep -f "^$panel" >/dev/null || fail "the taskbar was not started again after the crash"
none bar 0 0 255 || fail "the widget that crashed is drawn again"
wait_until 10 sh -c "pgrep -f '^$panel' >/dev/null" && sleep 2 &&
	pgrep -f "^$panel" >/dev/null || fail "the taskbar keeps crashing"

# saved again: a new chance
save 5 0 0 1
wait_until 30 shows bar 0 0 255 || fail "the widget saved again after its crash is not shown"
[ -e "$cache/probe.crashed" ] && fail "the crash mark stayed after the new build"

# written for api 1: the version before the menu entries still loads
probe_source 6 1 1 0 | sed 's/\.api = TW_WIDGET_API/.api = 1/' > "$folder/.probe.c.tmp" &&
	mv -f "$folder/.probe.c.tmp" "$folder/probe.c"
wait_until 30 shows bar 255 255 0 || fail "a widget written for api 1 is no longer loaded"

# its own menu entries: at the top of the card's right-click menu, the chosen one reaches it
sleep 1.5 # a new build is told apart by its file's time, to the second
cat > "$folder/.probe.c.tmp" <<'EOC'
#include <stdio.h>
#include <stdlib.h>
#include <tilewin-widget.h>
static void draw(struct tw_widget *w, void *state, cairo_t *cr, double width, double height) {
	cairo_set_source_rgb(cr, 0, 1, 1);
	cairo_paint(cr);
}
static void menu(struct tw_widget *w, void *state, struct tw_menu *m) {
	tw_menu_add(m, "First of its own", 7, true);
	tw_menu_separator(m);
	tw_menu_add(m, "Second of its own", 8, false);
}
static void chosen(struct tw_widget *w, void *state, int id) {
	char path[512];
	snprintf(path, sizeof(path), "%s/chosen-%s-%s-%d", getenv("PROBE_DIR"),
		tw_widget_option(w, "where", "bar"), tw_widget_name(w), id);
	FILE *f = fopen(path, "w");
	if (f) {
		fclose(f);
	}
}
TW_WIDGET_CLASS = {
	.api = TW_WIDGET_API,
	.draw = draw,
	.menu = menu,
	.menu_chosen = chosen,
};
EOC
mv -f "$folder/.probe.c.tmp" "$folder/probe.c"
wait_until 30 shows desk 0 255 255 || fail "the widget with menu entries is not on the desktop"
wait_until 5 shows bar 0 255 255 || fail "the widget with menu entries is not on the taskbar"
# the middle of the widget's color within <x> <y> <width> <height>
middle() {
	grim -g "$1,$2 $3x$4" -t ppm - 2>/dev/null | python3 -I -c '
import sys
data = sys.stdin.buffer.read()
ox, oy, width = (int(v) for v in sys.argv[1:4])
px = data[len(data) - width * int(sys.argv[4]) * 3:]
at = [i // 3 for i in range(0, len(px), 3) if px[i:i + 3] == b"\0\xff\xff"]
if at:
    xs, ys = [i % width for i in at], [i // width for i in at]
    print(ox + (min(xs) + max(xs)) // 2, oy + (min(ys) + max(ys)) // 2)' "$@"
}
choose_first() { # <x> <y>: right click there, then the first entry of the menu
	"$pointer" 1280 720 move "$1" "$2" wait 100 rightclick "$1" "$2" >/dev/null 2>&1
	sleep 1
	"$keyboard" key none down key none return >/dev/null 2>&1
}
choose_first 60 60
wait_until 5 test -e "$PROBE_DIR/chosen-bar-probe:2-7" ||
	fail "the widget's first menu entry did not reach it ($(ls "$PROBE_DIR"))"
# the same name on the taskbar and the desktop: the one clicked gets it
for where in desk bar; do
	rm -f "$PROBE_DIR"/chosen-*
	case $where in
	desk) at=$(middle 400 0 880 600) ;;
	bar) at=$(middle 0 660 1280 60) ;;
	esac
	[ -n "$at" ] || { fail "code:probe is not seen ($where)"; continue; }
	choose_first $at
	wait_until 5 test -e "$PROBE_DIR/chosen-$where-probe-7" ||
		fail "the entry chosen on the $where did not reach that widget ($(cd "$PROBE_DIR" && ls -d chosen-* 2>/dev/null))"
done

# deleted: gone from the taskbar
rm "$folder/probe.c"
wait_until 10 none bar 0 255 255 || fail "the deleted widget is still drawn"
wait_until 10 test ! -e "$cache/probe.so" || fail "the deleted widget's build stayed"

# the examples
cp "$source_dir/widgets/moon.c" "$source_dir/widgets/pomodoro.c" "$folder/"
wait_until 60 sh -c "[ -e '$cache/moon.so' ] && [ -e '$cache/pomodoro.so' ]" ||
	fail "the examples did not compile: $(cat "$cache"/*.errors 2>/dev/null | head -5)"

"$msg" -s "$sock" -t get_version >/dev/null 2>&1 || fail "tileWin no longer answers"
if [ "$failures" -gt 0 ]; then
	grep -i "code widget\|panel" "$work/log" | tail -n 20
	echo "$failures check(s) failed"
	exit 1
fi
echo "all checks passed"
