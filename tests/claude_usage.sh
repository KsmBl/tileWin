#!/bin/sh
# The usage limits of Claude Code for the claude widget, with a Claude Code
# folder of the test's own (no real Claude Code is run or touched):
#  - "tilewin-claude-usage connect" puts itself before the folder's status line
#    and keeps the rest of settings.json; a settings.json it cannot read stays;
#  - the status line it becomes writes down rate_limits of the JSON Claude Code
#    hands it, runs the old status line with the same input and shows its output;
#    an old status line that hands the input to tileWin again runs once, also
#    when it took the place of tileWin's;
#  - a window not in the input keeps what was written down before;
#  - "disconnect" gives back the old status line and forgets the values;
#  - the widget on the taskbar draws the values, and again when they change;
#  - a click on it opens its flyout.
#
# usage: claude_usage.sh <build dir> <source dir>
set -u

build=$1
source_dir=$2
tool=$build/claude/tilewin-claude-usage
compositor=$build/sway/tilewin
msg=$build/swaymsg/tilewinmsg
panel=$build/panel/tilewin-panel
pointer=$build/tests/pointer-tool

for needed in "$tool" "$compositor" "$msg" "$panel" "$pointer"; do
	if [ ! -x "$needed" ]; then
		echo "$needed was not built: skipping"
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
claude=$work/claude-folder
export XDG_CONFIG_HOME=$work/config XDG_STATE_HOME=$work/state
export XDG_CACHE_HOME=$work/cache XDG_DATA_HOME=$work/data
export TILEWIN_DATADIR=$source_dir TILEWIN_NO_APP_TWEAKS=1 TILEWIN_NO_AGENT_SCAN=1 GSETTINGS_BACKEND=memory
export CLAUDE_CONFIG_DIR=$claude
mkdir -p "$XDG_CONFIG_HOME/tileWin" "$XDG_STATE_HOME" "$XDG_CACHE_HOME" "$XDG_DATA_HOME" "$claude"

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

json() { python3 -c 'import json, sys; d = json.load(open(sys.argv[1])); print(eval(sys.argv[2]))' "$@"; }
printf '{"oauthAccount": {"emailAddress": "me@example.org"}}\n' > "$claude/.claude.json"
cat > "$claude/settings.json" <<'EOF'
{
  "model": "opus",
  "statusLine": { "type": "command", "command": "printf 'old:'; cat", "padding": 2 }
}
EOF

# ---- connect
"$tool" connect "$claude" >/dev/null || fail "connect failed"
command=$(json "$claude/settings.json" 'd["statusLine"]["command"]')
case "$command" in
*tilewin-claude-usage*statusline*) ;;
*) fail "the status line is not tileWin's: $command" ;;
esac
[ "$(json "$claude/settings.json" 'd["model"]')" = opus ] || fail "connect lost the rest of settings.json"
[ "$(json "$claude/settings.json" 'd["statusLine"]["padding"]')" = 2 ] ||
	fail "connect lost the padding of the status line"
"$tool" connect "$claude" | grep -q 'connected already' || fail "a second connect did not see the first"

# ---- the status line: values written down, the old one shown
now=$(date +%s)
input=$(printf '{"model":{"display_name":"Opus"},"rate_limits":{"five_hour":{"used_percentage":23,"resets_at":%d},"seven_day":{"used_percentage":41,"resets_at":%d}}}' \
	$((now + 3600)) $((now + 3 * 86400)))
shown=$(printf '%s' "$input" | sh -c "$command")
case "$shown" in
old:*rate_limits*) ;;
*) fail "the old status line did not get the input or its output was not shown: $shown" ;;
esac
"$tool" list > "$work/list"
grep -q 'me@example.org' "$work/list" || fail "list does not name the account: $(cat "$work/list")"
grep -q '5h 23%' "$work/list" || fail "the 5-hour value was not written down: $(cat "$work/list")"
grep -q '7d 41%' "$work/list" || fail "the weekly value was not written down: $(cat "$work/list")"
# a window missing from the input keeps what was there
printf '{"rate_limits":{"five_hour":{"used_percentage":30,"resets_at":%d}}}' $((now + 3600)) |
	sh -c "$command" >/dev/null
"$tool" list > "$work/list"
grep -q '5h 30%' "$work/list" && grep -q '7d 41%' "$work/list" ||
	fail "a missing window was not kept: $(cat "$work/list")"

# ---- the history, for the charts of the flyout: a line each time the values change
history=$(ls "$XDG_STATE_HOME"/tileWin/claude-usage/*.history 2>/dev/null | head -n 1)
[ -n "$history" ] || fail "no history was written"
[ "$(wc -l < "$history" 2>/dev/null)" -eq 2 ] ||
	fail "the history does not have a line for each change: $(cat "$history" 2>/dev/null)"
grep -q " 30.0 $((now + 3600)) 41.0 $((now + 3 * 86400))\$" "$history" ||
	fail "the last line of the history is not the values: $(tail -n 1 "$history" 2>/dev/null)"
printf '{"rate_limits":{"five_hour":{"used_percentage":30,"resets_at":%d}}}' $((now + 3600)) |
	sh -c "$command" >/dev/null
[ "$(wc -l < "$history" 2>/dev/null)" -eq 2 ] || fail "the same values were written down again"

# ---- another session's older, lower value in the same window does not lower it
printf '{"rate_limits":{"five_hour":{"used_percentage":12,"resets_at":%d}}}' $((now + 3600)) |
	sh -c "$command" >/dev/null
"$tool" list | grep -q '5h 30%' || fail "an older, lower value lowered the 5-hour usage: $("$tool" list)"
[ "$(wc -l < "$history" 2>/dev/null)" -eq 2 ] || fail "an older, lower value went into the history"

# ---- a reset by hand: a newer window at 0%, then a session still running shows the old
# window: it is stale, the new window stays, also in the history
printf '{"rate_limits":{"five_hour":{"used_percentage":0,"resets_at":%d}}}' $((now + 18000)) |
	sh -c "$command" >/dev/null
"$tool" list | grep -q '5h 0%' || fail "the window started by a reset was not taken: $("$tool" list)"
printf '{"rate_limits":{"five_hour":{"used_percentage":61,"resets_at":%d}}}' $((now + 3600)) |
	sh -c "$command" >/dev/null
"$tool" list | grep -q '5h 0%' ||
	fail "a stale session's older window replaced the one after the reset: $("$tool" list)"
tail -n 1 "$history" | grep -q " 0.0 $((now + 18000)) " ||
	fail "the history went back to the older window: $(tail -n 1 "$history")"

# ---- a reset by hand that keeps the reset time: a session's answer lower than before
# is taken, while another session redrawing what it showed before changes nothing
week=$((now + 3 * 86400))
printf '{"session_id":"a","rate_limits":{"seven_day":{"used_percentage":97,"resets_at":%d}}}' $week |
	sh -c "$command" >/dev/null
printf '{"session_id":"b","rate_limits":{"seven_day":{"used_percentage":96,"resets_at":%d}}}' $week |
	sh -c "$command" >/dev/null
"$tool" list | grep -q '7d 97%' ||
	fail "a new session's first, lower value counted (it may be from long ago): $("$tool" list)"
printf '{"session_id":"b","rate_limits":{"seven_day":{"used_percentage":4,"resets_at":%d}}}' $week |
	sh -c "$command" >/dev/null
"$tool" list | grep -q '7d 4%' || fail "usage reset by hand was not taken: $("$tool" list)"
printf '{"session_id":"a","rate_limits":{"seven_day":{"used_percentage":97,"resets_at":%d}}}' $week |
	sh -c "$command" >/dev/null
"$tool" list | grep -q '7d 4%' || fail "a session redrawing its stale value raised it again: $("$tool" list)"
tail -n 1 "$history" | grep -q " 4.0 $week\$" ||
	fail "the history did not take the reset by hand: $(tail -n 1 "$history")"

# ---- a session that stayed behind: its first value in a window, lower than the
# others' answers, and its redraws change nothing; a reset by hand counts once the
# session that shows it shows its value change again below what was written down
five=$((now + 6 * 3600)) # (after the window of the reset above)
send() { # session 5h
	printf '{"session_id":"%s","rate_limits":{"five_hour":{"used_percentage":%s,"resets_at":%d}}}' \
		"$1" "$2" $five | sh -c "$command" >/dev/null
}
send c 30
send c 42
send d 21 # its first value in this window, from an answer long ago
"$tool" list | grep -q '5h 42%' || fail "a session's first, older value lowered the usage: $("$tool" list)"
send d 21
"$tool" list | grep -q '5h 42%' || fail "a session redrawing its older value lowered the usage: $("$tool" list)"
tail -n 1 "$history" | grep -q " 42.0 $five " ||
	fail "the older value went into the history: $(tail -n 1 "$history")"
send c 43
send c 6 # reset by hand: not yet, it may be an older answer
"$tool" list | grep -q '5h 43%' || fail "one lower value of a session counted as a reset: $("$tool" list)"
send c 7
"$tool" list | grep -q '5h 7%' || fail "a reset by hand was not taken once it went on: $("$tool" list)"
send d 21 # the one behind, redrawn: higher than after the reset, but old
"$tool" list | grep -q '5h 7%' || fail "a redrawn old value undid the reset by hand: $("$tool" list)"
send d 22 # an answer it got now
"$tool" list | grep -q '5h 22%' || fail "a new answer after the reset was not taken: $("$tool" list)"

# Claude can move an unexpired weekly deadline earlier. An old session's
# readings for the superseded deadline must stay out of the cache and history.
earlier_week=$((week - 11 * 3600))
send_week() {
	printf '{"session_id":"%s","rate_limits":{"seven_day":{"used_percentage":%s,"resets_at":%d}}}' \
		"$1" "$2" "$3" | sh -c "$command" >/dev/null
}
send_week a 100 "$week"
send_week e 82 "$earlier_week"
send_week a 100 "$week"
send_week a 99 "$week"
send_week f 100 "$week"
"$tool" list | grep -q '7d 82%' || fail "an earlier weekly deadline did not replace the full quota"
tail -n 1 "$history" | grep -q " 82.0 $earlier_week\$" ||
	fail "the history did not record the earlier weekly deadline"

# ---- a settings.json it cannot read stays as it is
mkdir -p "$work/broken"
echo '{ this is not json' > "$work/broken/settings.json"
"$tool" connect "$work/broken" >/dev/null 2>&1 && fail "connect took a settings.json it cannot read"
[ "$(cat "$work/broken/settings.json")" = '{ this is not json' ] || fail "a broken settings.json was changed"

# ---- the widget draws the values, and again when they change
sed -e 's/^\tright tray keyboard volume/\tright claude tray keyboard volume/' \
	"$source_dir/config/taskbar.conf" > "$XDG_CONFIG_HOME/tileWin/taskbar.conf"
cat > "$work/tilewin.conf" <<EOF
wallpaper solid #204070
session_restore no
animations off
panel_command $panel
output HEADLESS-1 mode --custom 1280x720 pos 0 0
exec sh -c 'printf %s "\$WAYLAND_DISPLAY" > $work/display'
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
bar() { grim -g "600,680 680x40" "$work/bar.png" 2>/dev/null && md5sum < "$work/bar.png"; }
wait_still 15 bar
before=$(bar)
printf '{"rate_limits":{"five_hour":{"used_percentage":97,"resets_at":%d},"seven_day":{"used_percentage":88,"resets_at":%d}}}' \
	$((now + 3600)) "$earlier_week" | sh -c "$command" >/dev/null
# the widget looks again every five seconds
wait_until 12 sh -c "[ \"\$(grim -g '600,680 680x40' - 2>/dev/null | md5sum)\" != '$before' ]" ||
	fail "the taskbar did not show the new values"

# ---- a click opens the flyout above the taskbar
above() { grim -g "600,200 680x470" - 2>/dev/null | md5sum; }
wait_still 5 above
closed=$(above)
"$pointer" 1280 720 click 925 700 >/dev/null 2>&1 # the widget, first in the right section
wait_until 5 sh -c "[ \"\$(grim -g '600,200 680x470' - 2>/dev/null | md5sum)\" != '$closed' ]" ||
	fail "a click on the widget opened no flyout"

# A different account in the same folder has its own limits.
printf '{"oauthAccount":{"emailAddress":"second@example.org"}}\n' > "$claude/.claude.json"
new_account_week=$((earlier_week - 3 * 3600))
send_week e 32 "$new_account_week"
"$tool" list | grep -q '7d 32%' || fail "the switched account inherited the old weekly usage"
tail -n 1 "$history" | grep -q " 32.0 $new_account_week\$" ||
	fail "the history did not record the switched account's quota"

# ---- a status line that hands its input to tileWin again runs once, not without
# end (like a status bar that feeds tileWin): kept as the old one, or put in
# place of tileWin's while tileWin still keeps it as the old one
cat > "$work/feeder" <<EOF
#!/bin/sh
echo run >> "$work/feeder.log"
"$tool" statusline --dir "$claude" >/dev/null
echo feeder
EOF
chmod +x "$work/feeder"
kept=$XDG_STATE_HOME/tileWin/claude-usage/$(printf %s "$claude" | tr / -).json
[ -f "$kept" ] || fail "the old status line is not kept in $kept"
cp "$kept" "$work/kept.json"
cp "$claude/settings.json" "$work/settings.json"
printf '{"type":"command","command":"%s"}\n' "$work/feeder" > "$kept"
rm -f "$work/feeder.log"
shown=$(printf '%s' "$input" | timeout 10 sh -c "$command")
[ "$shown" = feeder ] || fail "the old status line feeding tileWin was not shown: $shown"
[ "$(wc -l < "$work/feeder.log")" -eq 1 ] ||
	fail "the old status line feeding tileWin ran $(wc -l < "$work/feeder.log") times"
python3 -c 'import json, sys; d = json.load(open(sys.argv[1])); d["statusLine"]["command"] = sys.argv[2]; json.dump(d, open(sys.argv[1], "w"))' \
	"$claude/settings.json" "$work/feeder"
rm -f "$work/feeder.log"
shown=$(printf '%s' "$input" | timeout 10 "$work/feeder")
[ "$shown" = feeder ] || fail "the status line in place of tileWin's was not shown: $shown"
[ "$(wc -l < "$work/feeder.log")" -eq 1 ] ||
	fail "the status line in place of tileWin's ran $(wc -l < "$work/feeder.log") times"
sleep 0.3
pgrep -f "$work/feeder" >/dev/null && fail "status lines are still running after it"
cp "$work/kept.json" "$kept"
cp "$work/settings.json" "$claude/settings.json"

# ---- disconnect
"$tool" disconnect "$claude" >/dev/null || fail "disconnect failed"
[ "$(json "$claude/settings.json" 'd["statusLine"]["command"]')" = "printf 'old:'; cat" ] ||
	fail "disconnect did not give back the old status line: $(cat "$claude/settings.json")"
"$tool" list | grep -q '5h' && fail "disconnect left the values behind"

ipc -t get_version >/dev/null 2>&1 || fail "tileWin no longer answers"
if [ "$failures" -gt 0 ]; then
	echo "$failures check(s) failed"
	exit 1
fi
echo "all checks passed"
