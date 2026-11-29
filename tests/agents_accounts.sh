#!/bin/bash
# The AI agent usage widget with what the accounts say (account_checks), with a
# stand-in for codex and the readings of Antigravity (no real agent is run or
# touched):
#  - a portable Codex (a folder of its own with its login, no session logs) is
#    asked with that folder as $CODEX_HOME, and what its account answers is
#    shown: its 5-hour limit is there on the taskbar;
#  - Antigravity's 5-hour limit that is "disabled" while the weekly one is used
#    up still shows what of it was used, on the taskbar and in
#    "tilewin-claude-usage agy-statusline" (not "5h —");
#  - All agents in one chart greys the name of an account in its legend while
#    one of its limits is used up (the weeks of Codex and of Antigravity's
#    Gemini here), not that of one that has room left (Antigravity's 3P).
# What is shown is read with tesseract.
#
# usage: agents_accounts.sh <build dir> <source dir>
set -u

build=$1
source_dir=$2
tool=$build/claude/tilewin-claude-usage
compositor=$build/sway/tilewin
msg=$build/swaymsg/tilewinmsg
panel=$build/panel/tilewin-panel

for needed in "$tool" "$compositor" "$msg" "$panel"; do
	if [ ! -x "$needed" ]; then
		echo "$needed was not built: skipping"
		exit 77
	fi
done
for needed in grim tesseract python3; do
	if ! command -v "$needed" >/dev/null 2>&1; then
		echo "$needed is not installed: skipping"
		exit 77
	fi
done
if ! python3 -c 'import PIL' 2>/dev/null; then
	echo "python3 has no PIL: skipping"
	exit 77
fi
if [ -z "${XDG_RUNTIME_DIR:-}" ]; then
	echo "no XDG_RUNTIME_DIR: skipping"
	exit 77
fi
. "$(dirname "$0")/wait.sh"

work=$(mktemp -d)
sock=$work/tilewin.sock
portable=$work/codex-portable
export XDG_CONFIG_HOME=$work/config XDG_STATE_HOME=$work/state
export XDG_CACHE_HOME=$work/cache XDG_DATA_HOME=$work/data
export TILEWIN_DATADIR=$source_dir TILEWIN_NO_APP_TWEAKS=1 TILEWIN_NO_AGENT_SCAN=1 GSETTINGS_BACKEND=memory
# the installed Codex folder: there, but without a login
export CODEX_HOME=$work/codex-installed HOME=$work/home
mkdir -p "$XDG_CONFIG_HOME/tileWin" "$XDG_STATE_HOME/tileWin/agent-usage/agy" "$XDG_CACHE_HOME" \
	"$XDG_DATA_HOME" "$portable" "$CODEX_HOME" "$HOME" "$work/bin"
echo '{"tokens":{}}' > "$portable/auth.json"
conf=$XDG_CONFIG_HOME/tileWin/taskbar.conf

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

now=$(date +%s)

# ---- the status line of Antigravity: a 5-hour limit "disabled" while the week is used up
agy_line() { # the status line for a Gemini 5h of 63% left, disabled or not
	printf '{"quota":{"gemini-5h":{"remaining_fraction":0.63,"reset_in_seconds":3600,"disabled":%s},"gemini-weekly":{"remaining_fraction":0,"reset_in_seconds":86400}},"terminal":{"width":100}}' "$1" |
		COLUMNS=100 "$tool" agy-statusline 2>/dev/null
}
line=$(agy_line true)
grep -q '5h .*37' <<< "$line" ||
	fail "agy-statusline drops the 5-hour limit that is disabled: $line"
grep -q '5h —' <<< "$line" && fail "agy-statusline says nothing of the disabled 5-hour limit: $line"

# ---- codex: answers only with the portable folder as $CODEX_HOME
cat > "$work/bin/codex" <<EOF
#!/usr/bin/env python3
import json, os, sys
with open("$work/codex-home", "a") as f:
    f.write(os.environ.get("CODEX_HOME", "") + "\n")
for line in sys.stdin:
    m = json.loads(line)
    if m.get("id") == 1:
        print(json.dumps({"id": 1, "result": {}}), flush=True)
    elif m.get("id") == 2:
        if os.environ.get("CODEX_HOME") != "$portable":
            print(json.dumps({"id": 2, "error": {"message": "authentication required"}}), flush=True)
        else:
            print(json.dumps({"id": 2, "result": {"rateLimits": {
                "primary": {"usedPercent": 41, "windowDurationMins": 300, "resetsAt": $now + 3600},
                "secondary": {"usedPercent": 100, "windowDurationMins": 10080,
                              "resetsAt": $now + 3 * 86400}}}}), flush=True)
EOF
chmod +x "$work/bin/codex"
export PATH=$work/bin:$PATH

# ---- Antigravity: Gemini's 5-hour limit disabled (its week used up), Claude/GPT with room
python3 - "$XDG_STATE_HOME/tileWin/agent-usage/agy/account.jsonl" "$now" <<'PY'
import sys, json, datetime
path, now = sys.argv[1], int(sys.argv[2])
iso = lambda t: datetime.datetime.fromtimestamp(t, datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
with open(path, "w") as f:
    for ago in range(7200, 0, -600):
        q = {"gemini-5h": {"remaining_fraction": 0.63, "reset_time": iso(now + 3600), "disabled": True},
             "gemini-weekly": {"remaining_fraction": 0, "reset_time": iso(now + 2 * 86400)},
             "3p-5h": {"remaining_fraction": 0.9, "reset_time": iso(now + 3600)},
             "3p-weekly": {"remaining_fraction": 0.8, "reset_time": iso(now + 3 * 86400)}}
        f.write(json.dumps({"at": now - ago, "data": {"quota": q, "pid": 0}}) + "\n")
PY

sed -e 's/^\tright tray keyboard volume/\tright agents tray keyboard volume/' \
	"$source_dir/config/taskbar.conf" > "$conf"
printf 'widget agents {\n\taccounts codex:%s antigravity\n\taccount_checks yes\n}\n' "$portable" >> "$conf"
printf 'desktop_widgets {\n\tagents {\n\t\tstyle overlay\n\t\tsize 6x4\n\t}\n}\n' >> "$conf"
cat > "$work/tilewin.conf" <<EOF
wallpaper solid #204070
session_restore no
animations off
panel_command $panel
output HEADLESS-1 mode --custom 1280x900 pos 0 0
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

# the words in a part of the screen: "word x y w h"
words() { # x y w h
	grim -g "$1,$2 ${3}x$4" "$work/part.png" 2>/dev/null || return 1
	python3 - "$work/part.png" "$1" "$2" <<'PY'
import subprocess, sys
from PIL import Image, ImageOps, ImageStat
path, ox, oy = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
im = Image.open(path).convert("L")
if ImageStat.Stat(im).mean[0] < 128:
    im = ImageOps.invert(im)
im = ImageOps.autocontrast(im)
im = im.resize((im.width * 3, im.height * 3), Image.LANCZOS)
im.save(path + ".ocr.png")
tsv = subprocess.run(["tesseract", path + ".ocr.png", "-", "--psm", "11", "tsv"],
    capture_output=True, text=True).stdout
for line in tsv.splitlines()[1:]:
    f = line.split("\t")
    if len(f) == 12 and f[11].strip():
        print(f[11].strip(), ox + int(f[6]) // 3, oy + int(f[7]) // 3, int(f[8]) // 3, int(f[9]) // 3)
PY
}
has() { grep -q "^$1" "$work/seen"; }

# ---- the taskbar: Codex's 5-hour limit from its account, Gemini's disabled one
for _ in $(seq 1 30); do
	words 0 864 1280 36 > "$work/seen"
	has 41 && has 37 && break
	sleep 1
done
grep -qx "$portable" "$work/codex-home" ||
	fail "codex was not asked with the portable folder as CODEX_HOME: $(tr '\n' ' ' < "$work/codex-home" 2>/dev/null)"
has 41 || fail "the taskbar does not show what the Codex account said (41%): $(tr '\n' ' ' < "$work/seen" | head -c 300)"
has 37 || fail "the taskbar drops Gemini's disabled 5-hour limit (37%): $(tr '\n' ' ' < "$work/seen" | head -c 300)"

# ---- the legend of All agents in one chart: Codex (its week used up) greyed, C/GPT not
# (the legend: the bottom row of the card in the top right corner)
legend() {
	words 600 0 680 500 > "$work/card"
	local y
	y=$(awk '$1 ~ /^(Sun|Mon|Tue|Wed|Thu|Fri|Sat)$/ && $3 > y { y = $3 } END { print y + 0 }' "$work/card")
	[ "$y" -gt 0 ] && words 610 $((y + 12)) 600 34 > "$work/seen"
}
for _ in $(seq 1 20); do
	legend && grep -q '3P' "$work/seen" && break
	sleep 1
done
# Each entry of the legend by its swatch (a small bar of its color): how far the
# darkest or lightest pixels of its name are from the card, in the order drawn
# (Codex, AGY Gemini, AGY 3P). The greyed ones are not read by tesseract at all.
y3=$(awk '$1 ~ /3P/ { print $3; exit }' "$work/seen")
if [ -z "$y3" ]; then
	fail "no legend at the bottom of the card: $(tr '\n' ' ' < "$work/seen" | head -c 300)"
else
	grim -g "610,$((y3 - 4)) 600x20" "$work/row.png"
	python3 - "$work/row.png" > "$work/entries" <<'PY'
import sys, colorsys
from PIL import Image
im = Image.open(sys.argv[1]).convert("RGB")
w, h = im.size
def swatch(x):
    hits = 0
    for y in range(h):
        r, g, b = (c / 255 for c in im.getpixel((x, y)))
        _, l, sat = colorsys.rgb_to_hls(r, g, b)
        hits += sat > 0.5 and 0.2 < l < 0.8
    return 2 <= hits <= 6 # (the swatch, not the wallpaper beside the card)
starts, x = [], 0
while x < w:
    if swatch(x):
        starts.append(x)
        x += 10
    x += 1
for i, sx in enumerate(starts):
    end = starts[i + 1] - 4 if i + 1 < len(starts) else min(w, sx + 110)
    px = sorted(sum(im.getpixel((x, y))) // 3 for x in range(sx + 12, end) for y in range(h))
    back = px[len(px) // 2]
    print(max(abs(px[0] - back), abs(px[-1] - back)))
PY
	read -r codex_c gemini_c room_c < <(tr '\n' ' ' < "$work/entries")
	if [ -z "${room_c:-}" ]; then
		fail "the legend has not three entries: $(tr '\n' ' ' < "$work/entries")"
	else
		[ "$codex_c" -lt $((room_c * 3 / 4)) ] ||
			fail "Codex, its week used up, is not greyed in the legend ($codex_c against $room_c)"
		[ "$gemini_c" -lt $((room_c * 3 / 4)) ] ||
			fail "AGY Gemini, its week used up, is not greyed in the legend ($gemini_c against $room_c)"
	fi
fi

ipc -t get_version >/dev/null 2>&1 || fail "tileWin no longer answers"
if [ "$failures" -gt 0 ]; then
	echo "$failures check(s) failed"
	exit 1
fi
echo "all checks passed"
