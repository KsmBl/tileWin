#!/bin/sh
# The settings leave NVIDIA's Vulkan driver out when another graphics card is
# there: loading it wakes a sleeping NVIDIA card, which held the first frame
# back by about two seconds. With stand-ins of the cards (TILEWIN_SYS_DRM) and
# a stand-in of NVIDIA's driver for the Vulkan loader, whose messages tell what
# it loaded: an Intel and an NVIDIA card leave it out, NVIDIA alone keeps it,
# and so do Vulkan's drivers picked by hand.
#
# usage: settings_gpu.sh <build dir> <source dir>
set -u

build=$1
compositor=$build/sway/tilewin
msg=$build/swaymsg/tilewinmsg
settings=$build/settings/tilewin-settings

for needed in "$compositor" "$msg" "$settings"; do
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
export XDG_CONFIG_HOME=$work/config XDG_STATE_HOME=$work/state
export XDG_CACHE_HOME=$work/cache XDG_DATA_HOME=$work/data
export TILEWIN_NO_APP_TWEAKS=1 TILEWIN_NO_AGENT_SCAN=1 GSETTINGS_BACKEND=memory GIO_USE_VFS=local
mkdir -p "$XDG_CONFIG_HOME/tileWin" "$XDG_STATE_HOME" "$XDG_CACHE_HOME" "$XDG_DATA_HOME"

failures=0
fail() {
	echo "FAIL: $1"
	failures=$((failures + 1))
}
cleanup() {
	"$msg" -s "$sock" exit >/dev/null 2>&1
	wait_until 5 sh -c "! pgrep -f '^[^ ]*/tilewin -c $work/' >/dev/null"
	rm -rf "$work"
}
trap cleanup EXIT
trap 'exit 1' INT TERM

cat > "$work/tilewin.conf" <<EOF
session_restore no
panel_command true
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

# a stand-in of NVIDIA's Vulkan driver: the loader goes by the name of its file
mkdir -p "$work/icd"
cat > "$work/icd/nvidia_icd.json" <<EOF
{ "file_format_version": "1.0.1",
  "ICD": { "library_path": "$work/icd/libGLX_nvidia_none.so.0", "api_version": "1.3.0" } }
EOF
card() { # <name> <vendor>
	mkdir -p "$work/drm/$1/device" "$work/drm/$1-eDP-1"
	echo "$2" > "$work/drm/$1/device/vendor"
}

# <what>: starts the settings until the window is up, and tells whether the
# loader left NVIDIA's driver out
run() {
	"$msg" -s "$sock" '[app_id="org.tilewin.Settings"] kill' >/dev/null 2>&1
	sleep 0.5
	env TILEWIN_SYS_DRM="$work/drm" VK_ADD_DRIVER_FILES="$work/icd/nvidia_icd.json" \
		VK_LOADER_DEBUG=driver "$@" "$settings" > "$work/out" 2>&1 &
	wait_until 20 sh -c "'$msg' -s '$sock' -t get_tree | grep -q '\"app_id\": \"org.tilewin.Settings\"'" ||
		fail "the settings never came up"
	sleep 1
}
left_out() { grep -q 'nvidia_icd.json.*disabled by env var' "$work/out"; }
loaded() { grep -q "nvidia_icd.json" "$work/out"; }

card card0 0x8086
card card1 0x10de
run env -u GSK_RENDERER
if ! grep -q "Vulkan Loader" "$work/out"; then
	echo "GTK did not draw with Vulkan here: skipping"
	exit 77
fi
left_out || fail "with an Intel and an NVIDIA card the NVIDIA driver was loaded"
run env -u GSK_RENDERER VK_LOADER_DRIVERS_SELECT='*'
left_out && fail "with drivers picked by hand it still left NVIDIA's out"
rm -rf "$work/drm/card0" "$work/drm/card0-eDP-1"
run env -u GSK_RENDERER
loaded || fail "the loader did not see the stand-in of NVIDIA's driver"
left_out && fail "with an NVIDIA card alone its driver was left out"

[ "$failures" -eq 0 ] && echo "all checks passed" || echo "$failures check(s) failed"
[ "$failures" -eq 0 ]
