#!/bin/sh
# The checks for system updates the taskbar starts on its own, with no updates
# widget placed (panel/updates_auto.c):
#  - with updates_check no in taskbar.conf, none is started; taken out, one is,
#    with the notification (updates_notify yes, the default);
#  - with updates_notify no, the check after it is --quiet;
#  - updates_check_every in minutes (30m, 15m) waits that long between checks;
#  - "tilewin-updates check"
# runs with SIGCHLD and SIGPIPE at their defaults, not ignored as in the
# taskbar: an ignored SIGCHLD stays so across exec, and pacman then gets no
# exit status from its own download step, so every check failed with "Cannot
# fetch updates". A stand-in tilewin-updates writes down what a program it
# starts has ignored (not what the shell has: bash catches SIGCHLD itself, but
# gives the programs it starts the ignored one back).
#
# usage: updates_check.sh <build dir> <source dir>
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
if [ ! -r /proc/self/status ]; then
	echo "no /proc: skipping"
	exit 77
fi
if [ -z "${XDG_RUNTIME_DIR:-}" ]; then
	echo "no XDG_RUNTIME_DIR: skipping"
	exit 77
fi
. "$(dirname "$0")/wait.sh"

work=$(mktemp -d)
sock=$work/tilewin.sock
export XDG_CONFIG_HOME=$work/config XDG_STATE_HOME=$work/state
export XDG_CACHE_HOME=$work/cache XDG_DATA_HOME=$work/data
export TILEWIN_DATADIR=$source_dir TILEWIN_NO_APP_TWEAKS=1 GSETTINGS_BACKEND=memory
export TILEWIN_UPDATES_FIRST_CHECK_S=1
mkdir -p "$XDG_CONFIG_HOME/tileWin" "$XDG_STATE_HOME" "$XDG_CACHE_HOME" "$XDG_DATA_HOME" "$work/bin"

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

# the stand-in: the signals sed, started by it, has ignored (a mask in hex),
# and a status that says it checked
cat > "$work/bin/tilewin-updates" <<EOS
#!/bin/sh
sed -n 's/^SigIgn:[[:space:]]*//p' /proc/self/status > '$work/started.new'
mv '$work/started.new' '$work/started'
echo "\$*" >> '$work/args'
mkdir -p '$XDG_STATE_HOME/tileWin/updates'
printf '%s\n' state=idle manager=pacman count=0 "checked=\$(cat '$work/checked-at' 2>/dev/null || date +%s)" \
	> '$XDG_STATE_HOME/tileWin/updates/status'
EOS
chmod +x "$work/bin/tilewin-updates"
export PATH="$work/bin:$PATH"

# no updates widget anywhere: the taskbar checks all the same
conf=$XDG_CONFIG_HOME/tileWin/taskbar.conf
sed 's/ updates / /' "$source_dir/config/taskbar.conf" > "$conf"
grep -qw updates "$conf" && grep -v '^#' "$conf" | grep -qw updates &&
	{ echo "the updates widget is still in the test's taskbar.conf"; exit 1; }
echo "updates_check no" >> "$conf"
cat > "$work/tilewin.conf" <<EOT
wallpaper solid #204070
session_restore no
animations off
panel_command $panel
output HEADLESS-1 mode --custom 1280x720 pos 0 0
exec sh -c 'printf %s "\$WAYLAND_DISPLAY" > $work/display'
EOT
env -u WAYLAND_DISPLAY -u DISPLAY WLR_BACKENDS=headless WLR_HEADLESS_OUTPUTS=1 \
	WLR_RENDERER=pixman WLR_LIBINPUT_NO_DEVICES=1 SWAYSOCK="$sock" TILEWINSOCK="$sock" \
	"$(dirname "$0")/session.sh" "$compositor" -c "$work/tilewin.conf" > "$work/log" 2>&1 &
if ! wait_for_file 15 "$work/display"; then
	echo "the nested compositor never came up"
	tail -n 3 "$work/log"
	exit 1
fi

sleep 6
[ -e "$work/started" ] && fail "a check was started with updates_check no"
sed -i '/^updates_check no$/d' "$conf" # as the settings page writes it: the key gone

if wait_for_file 20 "$work/started"; then
	read -r ignored < "$work/started"
	mask=$((0x$ignored))
	# SIGPIPE is 13, SIGCHLD 17: bits 12 and 16 of the mask
	[ $((mask & (1 << 16))) -eq 0 ] || fail "the check was started with SIGCHLD ignored ($ignored)"
	[ $((mask & (1 << 12))) -eq 0 ] || fail "the check was started with SIGPIPE ignored ($ignored)"
	grep -q -- --quiet "$work/args" && fail "the check was quiet with updates_notify at its default"
else
	fail "the taskbar never started a check without the widget"
fi

# notifying off, and the last check long ago: the next one is quiet
echo "updates_notify no" >> "$conf"
sleep 2
rm -f "$work/started"
printf '%s\n' state=idle manager=pacman count=0 "checked=$(( $(date +%s) - 7 * 3600 ))" \
	> "$XDG_STATE_HOME/tileWin/updates/status"
date +%s > "$work/checked-at"
if wait_for_file 15 "$work/started"; then
	tail -n 1 "$work/args" | grep -q -- --quiet || fail "with updates_notify no the check was not quiet"
else
	fail "a check older than 6 hours was not done again"
fi

# minutes: the last check 20 minutes ago is not old enough for "30m", it is for "15m"
echo "updates_check_every 30m" >> "$conf"
sleep 2
twenty=$(( $(date +%s) - 20 * 60 ))
echo "$twenty" > "$work/checked-at"
printf '%s\n' state=idle manager=pacman count=0 "checked=$twenty" \
	> "$XDG_STATE_HOME/tileWin/updates/status"
rm -f "$work/started"
sleep 6
[ -e "$work/started" ] && fail "a check 20 minutes old was done again with updates_check_every 30m"
sed -i 's/^updates_check_every 30m$/updates_check_every 15m/' "$conf"
wait_for_file 15 "$work/started" ||
	fail "a check 20 minutes old was not done again with updates_check_every 15m"

ipc -t get_version >/dev/null 2>&1 || fail "tileWin no longer answers"
pgrep -f "^$panel" >/dev/null || fail "the panel is gone"
if [ "$failures" -gt 0 ]; then
	echo "$failures check(s) failed"
	exit 1
fi
echo "all checks passed"
