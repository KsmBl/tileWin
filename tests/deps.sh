#!/bin/sh
# tilewin-deps with a stand-in pacman and sudo (nothing real is installed):
#  - with everything there nothing is installed and no password asked for;
#  - what is missing is installed in one go, through $TILEWIN_SUDO;
#  - an optional package removed after it was offered is not installed again,
#    one new to the lists is, and one tileWin cannot run without always is;
#  - an optional package that cannot be had does not keep out the others and
#    is only a warning; a required one that cannot be had fails;
#  - runtime leaves out what only building takes;
#  - "missing" only says what is missing and installs nothing.
#
# usage: deps.sh <build dir> <source dir>
set -u

deps=$2/scripts/tilewin-deps
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
failures=0
fail() {
	echo "FAIL: $1"
	failures=$((failures + 1))
}

mkdir -p "$work/bin" "$work/state"
export XDG_STATE_HOME=$work/state
state=$work/state/tileWin/deps-offered
# pacman: -T says what of the names is not in $work/installed; -S installs into
# it, unless one of the names is in $work/unavailable
cat > "$work/bin/pacman" <<EOS
#!/bin/sh
case \$1 in
-T)
	shift
	rc=0
	for p; do grep -qxF "\$p" "$work/installed" || { echo "\$p"; rc=127; }; done
	exit \$rc
	;;
-S)
	shift
	echo "pacman -S \$*" >> "$work/log"
	for p; do
		case \$p in -*) continue ;; esac
		grep -qxF "\$p" "$work/unavailable" 2>/dev/null && exit 1
	done
	for p; do case \$p in -*) ;; *) echo "\$p" >> "$work/installed" ;; esac; done
	;;
esac
EOS
cat > "$work/bin/sudo" <<EOS
#!/bin/sh
echo "sudo \$1" >> "$work/log"
exec "\$@"
EOS
# a sound server and brightnessctl there: no extras whatever this computer has
for p in pipewire-pulse brightnessctl; do
	printf '#!/bin/sh\n' > "$work/bin/$p"
done
chmod +x "$work/bin/"*
PATH=$work/bin:$PATH
export PATH TILEWIN_SUDO=sudo

run() { bash "$deps" "$@" > "$work/out" 2>&1; }

# all there: nothing to do
bash "$deps" list build > "$work/all"
cp "$work/all" "$work/installed"
: > "$work/log"
run build || fail "with everything there it failed: $(cat "$work/out")"
grep -q "are installed" "$work/out" || fail "it does not say all is there: $(cat "$work/out")"
[ -s "$work/log" ] && fail "with everything there it ran: $(cat "$work/log")"

# pacman-contrib and fakeroot missing (the updates widget): installed in one go
grep -v -e '^pacman-contrib$' -e '^fakeroot$' "$work/all" > "$work/installed"
rm -f "$state"
: > "$work/log"
run runtime || fail "installing the missing ones failed: $(cat "$work/out")"
grep -q "^sudo pacman$" "$work/log" || fail "it did not ask through sudo: $(cat "$work/log")"
[ "$(grep -c '^pacman -S' "$work/log")" = 1 ] || fail "not in one go: $(cat "$work/log")"
grep -q "^pacman -S --needed --noconfirm pacman-contrib fakeroot$" "$work/log" ||
	fail "it did not install just those two: $(cat "$work/log")"
grep -qxF pacman-contrib "$state" || fail "what was offered is not written down"

# removed by hand afterwards: not installed again; a required one is
grep -v -e '^pacman-contrib$' -e '^xfce4-terminal$' -e '^wlroots0.20$' "$work/all" > "$work/installed"
: > "$work/log"
run runtime || fail "the second run failed: $(cat "$work/out")"
grep -q "pacman-contrib\|xfce4-terminal" "$work/log" &&
	fail "an optional package removed by hand came back: $(cat "$work/log")"
grep -q "^pacman -S --needed --noconfirm wlroots0.20$" "$work/log" ||
	fail "a required package missing was not installed: $(cat "$work/log")"

# a package new to the lists (not offered before) is installed
grep -vxF tesseract "$state" > "$state.x" && mv "$state.x" "$state"
grep -v -e '^tesseract$' -e '^pacman-contrib$' "$work/all" > "$work/installed"
: > "$work/log"
run runtime || fail "the run with a new package failed: $(cat "$work/out")"
grep -q "^pacman -S --needed --noconfirm tesseract$" "$work/log" ||
	fail "a package new to the lists was not installed: $(cat "$work/log")"

# an optional package that cannot be had keeps out nothing else, and is a warning
rm -f "$state"
grep -v -e '^tesseract$' -e '^fakeroot$' -e '^libinput$' "$work/all" > "$work/installed"
echo tesseract > "$work/unavailable"
: > "$work/log"
run runtime || fail "an optional package that cannot be had failed the run: $(cat "$work/out")"
grep -qxF libinput "$work/installed" || fail "the required one was kept out: $(cat "$work/log")"
grep -qxF fakeroot "$work/installed" || fail "the other optional one was kept out: $(cat "$work/log")"
grep -q "warning:.*tesseract" "$work/out" || fail "no warning names it: $(cat "$work/out")"

# a required one that cannot be had fails
echo gtk4 > "$work/unavailable"
grep -v -e '^gtk4$' "$work/all" > "$work/installed"
if run runtime; then
	fail "a required package that cannot be had counts as done"
fi
grep -q "could not install tileWin: gtk4" "$work/out" || fail "it does not say so: $(cat "$work/out")"
rm -f "$work/unavailable"

# runtime leaves out what only building takes; build does not
grep -v -e '^meson$' "$work/all" > "$work/installed"
: > "$work/log"
run runtime || fail "runtime failed: $(cat "$work/out")"
grep -q meson "$work/log" && fail "runtime installed meson: $(cat "$work/log")"
run build || fail "build failed: $(cat "$work/out")"
grep -q "^pacman -S --needed --noconfirm meson$" "$work/log" || fail "build did not install meson"

# missing: says, installs nothing, writes nothing down
rm -f "$state"
grep -v -e '^fakeroot$' "$work/all" > "$work/installed"
: > "$work/log"
bash "$deps" missing runtime > "$work/out" 2>&1 || fail "missing failed"
[ "$(cat "$work/out")" = fakeroot ] || fail "missing says: $(cat "$work/out")"
[ -s "$work/log" ] && fail "missing installed: $(cat "$work/log")"
[ -e "$state" ] && fail "missing wrote down what was offered"

if [ "$failures" -gt 0 ]; then
	echo "$failures check(s) failed"
	exit 1
fi
echo "all checks passed"
