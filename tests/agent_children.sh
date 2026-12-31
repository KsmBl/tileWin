#!/bin/bash
# The programs of the AI agents that the taskbar asks for an account's quota
# (codex, copilot; stand-ins here, no real agent is run or touched):
#  - one that ends as soon as it is started does not change how the taskbar
#    treats its children: SIGCHLD stays ignored, and those that end after it
#    leave no zombies (a taskbar of ten days had 1397);
#  - one that answers is asked all of it.
#
# usage: agent_children.sh <build dir> <source dir>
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
if ! command -v python3 >/dev/null 2>&1; then
	echo "python3 is not installed: skipping"
	exit 77
fi
if [ -z "${XDG_RUNTIME_DIR:-}" ]; then
	echo "no XDG_RUNTIME_DIR: skipping"
	exit 77
fi
. "$(dirname "$0")/wait.sh"

work=$(mktemp -d)
sock=$work/tilewin.sock
export HOME=$work/home XDG_CONFIG_HOME=$work/config XDG_STATE_HOME=$work/state
export XDG_CACHE_HOME=$work/cache XDG_DATA_HOME=$work/data
export TILEWIN_DATADIR=$source_dir TILEWIN_NO_APP_TWEAKS=1 TILEWIN_NO_AGENT_SCAN=1 GSETTINGS_BACKEND=memory
export CODEX_HOME=$work/codex-folder CLAUDE_CONFIG_DIR=$work/claude-folder
export PATH=$work/bin:$PATH AGENT_LOG=$work/asked
mkdir -p "$HOME" "$XDG_CONFIG_HOME/tileWin" "$XDG_STATE_HOME" "$XDG_CACHE_HOME" "$XDG_DATA_HOME" \
	"$CODEX_HOME/sessions" "$CLAUDE_CONFIG_DIR" "$work/bin"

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

# gone at once: a program that does nothing but end, without a C library to load
# first where that can be built (true is seldom fast enough to show the fault)
cat > "$work/gone.c" <<'EOC'
void _start(void) {
#if defined(__x86_64__)
	__asm__("mov $60, %eax; xor %edi, %edi; syscall");
#elif defined(__aarch64__)
	__asm__("mov x8, #93; mov x0, #0; svc #0");
#else
#error true instead
#endif
}
EOC
"${CC:-cc}" -static -nostdlib -o "$work/gone" "$work/gone.c" 2>/dev/null ||
	cp "$(command -v true)" "$work/gone"
for name in codex copilot claude agy; do
	cp "$work/gone" "$work/bin/$name"
done

sed -e 's/^\tright tray keyboard /\tright agents tray keyboard /' \
	"$source_dir/config/taskbar.conf" > "$XDG_CONFIG_HOME/tileWin/taskbar.conf"
printf '\nwidget agents {\n\taccount_checks yes\n}\n' >> "$XDG_CONFIG_HOME/tileWin/taskbar.conf"
cat > "$work/tilewin.conf" <<EOC
wallpaper solid #204070
session_restore no
animations off
panel_command $panel
output HEADLESS-1 mode --custom 1280x720 pos 0 0
exec sh -c 'printf %s "\$WAYLAND_DISPLAY" > $work/display'
EOC
env -u WAYLAND_DISPLAY -u DISPLAY WLR_BACKENDS=headless WLR_HEADLESS_OUTPUTS=1 \
	WLR_RENDERER=pixman WLR_LIBINPUT_NO_DEVICES=1 SWAYSOCK="$sock" TILEWINSOCK="$sock" \
	"$(dirname "$0")/session.sh" "$compositor" -c "$work/tilewin.conf" > "$work/log" 2>&1 &
if ! wait_for_file 15 "$work/display"; then
	echo "the nested compositor never came up"
	tail -n 3 "$work/log"
	exit 1
fi

# the taskbar of this session, by its socket (others may run)
taskbar() {
	for p in $(pgrep -f "^$panel"); do
		tr '\0' '\n' < "/proc/$p/environ" 2>/dev/null | grep -qx "SWAYSOCK=$sock" && echo "$p"
	done | tail -n 1
}
ignores_children() { # bit 16 of SigIgn: signal 17, SIGCHLD
	local mask
	mask=$(sed -n 's/^SigIgn:\t//p' "/proc/$1/status" 2>/dev/null)
	[ -n "$mask" ] && [ $((0x$mask & 0x10000)) -ne 0 ]
}
zombies() { ps -o stat= --ppid "$1" 2>/dev/null | grep -c Z; }

# whether one is gone before it can be watched is a matter of luck: several starts
for start in 1 2 3 4 5 6; do
	[ $start -gt 1 ] && { ipc restart panel >/dev/null; sleep 1; }
	wait_until 10 sh -c "pgrep -f '^$panel' >/dev/null"
	sleep 3
	pid=$(taskbar)
	[ -n "$pid" ] || { fail "the taskbar does not run"; break; }
	if ! ignores_children "$pid"; then
		fail "start $start: the taskbar no longer ignores SIGCHLD ($(zombies "$pid") zombies)"
		break
	fi
	[ "$(zombies "$pid")" -eq 0 ] || { fail "start $start: finished children stayed as zombies"; break; }
done

# ones that answer: each request gets there
cat > "$work/bin/codex" <<'EOS'
#!/usr/bin/env python3
import json, os, sys
for line in sys.stdin:
    asked = json.loads(line)
    with open(os.environ["AGENT_LOG"], "a") as log:
        log.write("codex %s %s\n" % (asked["method"], os.environ.get("CODEX_HOME")))
    if asked.get("id"):
        print(json.dumps({"id": asked["id"], "result": {"rateLimits": {}}}), flush=True)
EOS
cat > "$work/bin/copilot" <<'EOS'
#!/usr/bin/env python3
import json, os, sys
length = int(sys.stdin.readline().split(":")[1])
sys.stdin.readline()
asked = json.loads(sys.stdin.read(length))
with open(os.environ["AGENT_LOG"], "a") as log:
    log.write("copilot %s\n" % asked["method"])
EOS
chmod +x "$work/bin/codex" "$work/bin/copilot"
ipc restart panel >/dev/null
wait_until 20 grep -qx "codex account/rateLimits/read $CODEX_HOME" "$AGENT_LOG" ||
	fail "codex was not asked for its limits: $(cat "$AGENT_LOG" 2>/dev/null)"
wait_until 20 grep -qx "copilot account.getQuota" "$AGENT_LOG" ||
	fail "copilot was not asked for its quota: $(cat "$AGENT_LOG" 2>/dev/null)"
sleep 1
pid=$(taskbar)
[ -n "$pid" ] && ignores_children "$pid" || fail "the taskbar no longer ignores SIGCHLD after an answer"
[ "$(zombies "$pid")" -eq 0 ] || fail "an agent's program that answered stayed as a zombie"

if [ "$failures" -gt 0 ]; then
	echo "$failures check(s) failed"
	exit 1
fi
echo "all checks passed"
