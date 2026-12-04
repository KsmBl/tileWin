#!/bin/sh
# A game played with a controller alone keeps the screen saver (and so the
# dimming and the lock) away: libinput leaves controllers to the games, so
# tileWin reads along on the ones udev marks as joysticks. In a nested tileWin
# with a screen saver after 3 seconds without input and virtual controllers
# made through /dev/uinput:
#  - a controller there before tileWin started, its button pressed every
#    second, keeps the saver away; left alone, the saver starts;
#  - a stick that only twitches (the noise of one at rest) does not;
#  - a press ends the saver that runs;
#  - a controller plugged in later, its stick moved, keeps it away too.
#
# usage: gamepad_idle.sh <build dir> <source dir>
set -u

build=$1
source_dir=$2
compositor=$build/sway/tilewin
msg=$build/swaymsg/tilewinmsg
pad="python3 $(dirname "$0")/gamepad_tool.py"

for needed in "$compositor" "$msg"; do
	if [ ! -x "$needed" ]; then
		echo "$needed was not built: skipping"
		exit 77
	fi
done
for needed in python3 udevadm; do
	if ! command -v "$needed" >/dev/null 2>&1; then
		echo "$needed is not installed: skipping"
		exit 77
	fi
done
if [ ! -w /dev/uinput ]; then
	echo "/dev/uinput cannot be written (not in the input group?): skipping"
	exit 77
fi
if [ -z "${XDG_RUNTIME_DIR:-}" ]; then
	echo "no XDG_RUNTIME_DIR: skipping"
	exit 77
fi
. "$(dirname "$0")/wait.sh"

work=$(mktemp -d)
sock=$XDG_RUNTIME_DIR/tw-gamepad-$$.sock
export XDG_CONFIG_HOME=$work/config XDG_STATE_HOME=$work/state
export XDG_CACHE_HOME=$work/cache XDG_DATA_HOME=$work/data
export TILEWIN_DATADIR=$source_dir TILEWIN_NO_APP_TWEAKS=1 GSETTINGS_BACKEND=memory
mkdir -p "$XDG_CONFIG_HOME/tileWin" "$XDG_STATE_HOME" "$XDG_CACHE_HOME" "$XDG_DATA_HOME"

# the screen saver: says that it runs, and is gone once it is ended (its
# shell stays, so that it can be found by its name; the group is ended)
cat > "$work/saver.sh" <<EOS
#!/bin/sh
echo ran > "$work/saver-ran"
sleep 600
EOS
chmod +x "$work/saver.sh"

failures=0
fail() {
	echo "FAIL: $1"
	failures=$((failures + 1))
}
ipc() { "$msg" -s "$sock" "$@"; }
cleanup() {
	ipc exit >/dev/null 2>&1
	sleep 0.5
	pkill -f "$work/saver.sh" 2>/dev/null
	kill $(jobs -p) 2>/dev/null
	rm -rf "$work" "$sock"
}
trap cleanup EXIT
trap 'exit 1' INT TERM

saver_running() { pgrep -f "$work/saver.sh" >/dev/null 2>&1; }
saver_gone() { ! saver_running; }
# the steps of pressing every second for so many seconds
presses() {
	n=0
	while [ $n -lt "$1" ]; do
		printf 'press wait 1000 '
		n=$((n + 1))
	done
}

# the first controller, there before tileWin starts and kept for the run
$pad "tileWin test pad one" wait 1500 $(presses 7) wait 4000 \
	$(n=0; while [ $n -lt 12 ]; do printf 'stick 130 wait 250 stick 126 wait 250 '; n=$((n + 1)); done) \
	wait 1500 press wait 20000 > "$work/pad1.log" 2>&1 &
sleep 1
udevadm settle 2>/dev/null

cat > "$work/tilewin.conf" <<EOC
wallpaper solid #204070
session_restore no
remember_windows no
animations off
polkit_agent disable
panel_command true
idle_timeout screensaver 3
lock_command true
screensaver_command $work/saver.sh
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
started=$(date +%s)

# 0.5 s in: pressed every second for 7 seconds (the saver would come at 3)
sleep 6
[ -e "$work/saver-ran" ] && fail "the screen saver started while a button was pressed every second"
# then nothing for 4 seconds: the saver comes
wait_for_file 6 "$work/saver-ran" || fail "no screen saver once the controller was left alone"
# the stick twitching for 6 seconds: the saver stays; then a press ends it
rm -f "$work/saver-ran"
sleep 5
saver_running || fail "a twitching stick ended the screen saver"
wait_until 8 saver_gone ||
	fail "a press on the controller did not end the screen saver"

# a second controller, plugged in now: its stick moved every second
sleep 0.5
rm -f "$work/saver-ran"
$pad "tileWin test pad two" wait 1000 \
	$(n=0; while [ $n -lt 7 ]; do printf 'stick 250 wait 500 stick 5 wait 500 '; n=$((n + 1)); done) \
	> "$work/pad2.log" 2>&1
[ -e "$work/saver-ran" ] && fail "the screen saver started while a controller plugged in later was played"
grep -q . "$work/pad1.log" "$work/pad2.log" && cat "$work/pad1.log" "$work/pad2.log"

ipc -t get_version >/dev/null 2>&1 || fail "tileWin no longer answers"
if [ "$failures" -gt 0 ]; then
	echo "$failures check(s) failed"
	exit 1
fi
echo "all checks passed"
