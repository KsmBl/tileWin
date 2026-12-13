#!/bin/bash
# tilewin-updates and tilewin-updates-root, the two scripts behind the updates
# widget, with stand-ins for checkupdates, pacman, paccache, apt, dnf,
# systemctl, pkexec and notify-send that write down what they were asked:
#
#  - checking: the updates found and counted, none, a failure, pacman without
#    pacman-contrib; apt and dnf read as well
#  - notifying once of updates not seen before, not with --quiet
#  - installing: the bar from what pacman, apt and dnf print without a
#    terminal, checking again afterwards, a restart asked for when the kernel
#    was updated (not for its headers); the password not given; a failure with
#    pacman's reason
#  - a state left by one that was stopped is not believed
#  - the package cache: its size, cleaning it, the weekly clean-up on and off
#  - the root helper doing nothing but its commands; one at a time
#  - installing by themselves: switched on and off through the root helper; a
#    check that finds updates installs them through tilewin-updates-auto, which
#    does nothing while it is off; polkit not letting it, or a failure, is not
#    tried again by itself for the same updates
#  - tileWin itself: a newer release notified of once (not an older one, not
#    one a package manager updates); installing by themselves installs it
#    through the auto helper and restarts tileWin; one that has to be built, or
#    a failure, is said and not tried again for that release
#
# usage: updates_tools.sh <tilewin-updates> <tilewin-updates-root> <tilewin-updates-auto>
set -u

tool=$1
root_tool=$2
auto_tool=$3
for needed in flock awk du cksum; do
	if ! command -v "$needed" >/dev/null 2>&1; then
		echo "$needed is not installed: skipping"
		exit 77
	fi
done

work=$(mktemp -d)
[ -n "${UPDATES_TEST_KEEP:-}" ] && echo "files in $work" || trap 'rm -rf "$work"' EXIT
failures=0
fail() {
	echo "FAIL: $1"
	failures=$((failures + 1))
}
ok() { echo "ok   $1"; }
check() { # description, condition (shell, evaluated here)
	if eval "$2"; then ok "$1"; else fail "$1"; fi
}

export HOME=$work/home XDG_STATE_HOME=$work/home/state
mkdir -p "$HOME"
state=$XDG_STATE_HOME/tileWin/updates
bin=$work/bin
asked=$work/asked
mkdir -p "$bin" "$work/cache"
: > "$asked"

# ---------- stand-ins ----------

stub() { # name, body
	printf '#!/bin/bash\n%s\n' "$2" > "$bin/$1"
	chmod +x "$bin/$1"
}
# what checkupdates answers comes from a file: its exit code on the first line
answer() { # exit code, lines...
	local rc=$1
	shift
	{ echo "$rc"; printf '%s\n' "$@"; } > "$work/checkupdates.answer"
}
# (fail-once: the next call fails as a mirror out of reach does, then as answered)
stub checkupdates "echo call >> '$work/checkupdates.calls'
if [ -e '$work/fail-once' ]; then rm -f '$work/fail-once'; echo 'error: failed retrieving file core.db from mirror.example : Could not resolve host: mirror.example'; echo '==> ERROR: Cannot fetch updates'; exit 1; fi
rc=\$(head -1 '$work/checkupdates.answer'); tail -n +2 '$work/checkupdates.answer'; exit \$rc"
export TILEWIN_UPDATES_RETRY_S=0
stub pacman "echo \"pacman \$*\" >> '$asked'
if [ -f '$work/pacman.fail' ]; then echo 'error: failed to commit transaction (conflicting files)'; exit 1; fi
echo ':: Synchronizing package databases...'
echo 'Packages (3) firefox-134.0-1  linux-7.3.6.arch1-1  libnew-1.0-1'
echo ':: Retrieving packages...'
echo ':: Processing package changes...'
echo 'installing libnew...'
echo 'upgrading linux...'
echo 'upgrading firefox...'
echo ':: Running post-transaction hooks...'
echo '(1/2) Arming ConditionNeedsUpdate...'
echo 2 > '$work/checkupdates.answer'"
stub paccache "echo \"paccache \$*\" >> '$asked'; rm -f '$work/cache/'*"
stub systemctl "echo \"systemctl \$*\" >> '$asked'
case \"\$*\" in
	'enable --now paccache.timer') touch '$work/timer.on' ;;
	'disable --now paccache.timer') rm -f '$work/timer.on' ;;
	*is-enabled*) [ -f '$work/timer.on' ] ;;
esac"
stub fakeroot "exec \"\$@\""
stub notify-send "echo \"notify \$*\" >> '$asked'"
# pkexec: runs the helper as it is, or says the password was not given
stub pkexec "[ -f '$work/pkexec.dismiss' ] && exit 126; exec bash \"\$@\""

export PATH=$bin:$PATH
export TILEWIN_UPDATES_ROOT=$root_tool TILEWIN_UPDATES_TEST_PATH=$bin
export TILEWIN_UPDATES_MANAGER=pacman TILEWIN_UPDATES_CACHE=$work/cache
export TILEWIN_UPDATES_AUTO_HELPER=$auto_tool TILEWIN_UPDATES_AUTO_FLAG=$work/etc/updates-auto
# tileWin itself not looked at, but where it is tested below (no GitHub asked)
export TILEWIN_UPDATES_TILEWIN=
head -c 3000 /dev/zero > "$work/cache/firefox-133.0-1-x86_64.pkg.tar.zst"

value() { # key: from the status file
	sed -n "s/^$1=//p" "$state/status"
}
asked_for() { grep -qF -- "$1" "$asked"; }
notifications() { grep -c '^notify' "$asked"; }

# ---------- checking ----------

answer 0 "linux 7.3.5.arch1-1 -> 7.3.6.arch1-1" "firefox 133.0-1 -> 134.0-1"
bash "$tool" check
check "two updates found" '[ "$(value count)" = 2 ]'
check "the list: name, now, new" 'grep -qx $'"'"'firefox\t133.0-1\t134.0-1'"'"' "$state/list"'
check "idle after the check, with when" '[ "$(value state)" = idle ] && [ -n "$(value checked)" ]'
check "the size of the package cache" '[ "$(value cache)" -ge 3000 ]'
check "the weekly clean-up is off" '[ "$(value weekly)" = off ]'
check "notified of them" '[ "$(notifications)" = 1 ] && asked_for "2 updates are available"'
bash "$tool" check
check "not notified of the same updates again" '[ "$(notifications)" = 1 ]'
answer 0 "firefox 133.0-1 -> 134.0-2"
bash "$tool" check --quiet
check "--quiet: no notification of new updates" '[ "$(notifications)" = 1 ]'
answer 2
bash "$tool" check
check "none: counted as 0" '[ "$(value count)" = 0 ] && [ ! -s "$state/list" ]'
answer 1 "error: failed retrieving file 'extra.db' from mirror.example : Connection timed out" \
	"error: failed to synchronize all databases (unexpected error)" "==> ERROR: Cannot fetch updates"
: > "$work/checkupdates.calls"
bash "$tool" check
check "a failed check is an error, with pacman's words of what failed" \
	'[ "$(value state)" = error ] && [ "$(value message)" = "failed retrieving file '"'"'extra.db'"'"' from mirror.example : Connection timed out" ]'
check "  after trying three times" '[ "$(grep -c . "$work/checkupdates.calls")" = 3 ]'
answer 1 "==> ERROR: Cannot fetch updates"
bash "$tool" check
check "  without pacman's words, checkupdates' own" '[ "$(value message)" = "Cannot fetch updates" ]'
answer 0 "firefox 133.0-1 -> 134.0-1"
touch "$work/fail-once"
bash "$tool" check --quiet
check "a mirror out of reach for a moment: tried again, no error" '[ "$(value state)" = idle ] && [ "$(value count)" = 1 ]'
check "the checks are in the history: the failed one with why, the one tried again" \
	'grep -qP "\terror\tfailed retrieving file .extra.db. .* \(tries: 3\)$" "$state/history" && grep -qP "\tok\t1 updates \(tries: 2\)$" "$state/history"'
answer 2
bash "$tool" check --quiet
# without a tool: the stand-ins and the plain tools alone in PATH, so that the
# real checkupdates or fakeroot of this computer are not found either
plain=$work/plain
mkdir -p "$plain"
for t in bash awk mktemp date cksum cut grep sort mv rm mkdir cat du flock sed tail head; do
	ln -s "$(command -v "$t")" "$plain/$t"
done
without() { # tool, then the check
	mv "$bin/$1" "$bin/$1.off"
	PATH=$bin:$plain bash "$tool" check
	mv "$bin/$1.off" "$bin/$1"
}
without checkupdates
check "without pacman-contrib it says what is missing" 'grep -q '"'"'message=pacman-contrib is needed'"'"' "$state/status"'
without fakeroot
check "without fakeroot it says what is missing" 'grep -q '"'"'message=fakeroot is needed'"'"' "$state/status"'

# apt and dnf
stub apt "echo 'Listing...'; echo 'firefox-esr/stable-security 128.6.0esr-1~deb13u1 amd64 [upgradable from: 128.5.0esr-1~deb13u1]'"
TILEWIN_UPDATES_MANAGER=apt bash "$tool" check --quiet
check "apt: the upgradable packages" 'grep -qx $'"'"'firefox-esr\t128.5.0esr-1~deb13u1\t128.6.0esr-1~deb13u1'"'"' "$state/list"'
stub dnf "echo; echo 'firefox.x86_64          134.0-1.fc41          updates'; echo 'kernel-core.x86_64   6.12.9-200.fc41   updates'; exit 100"
TILEWIN_UPDATES_MANAGER=dnf bash "$tool" check --quiet
check "dnf: the packages without their architecture" '[ "$(value count)" = 2 ] && grep -qx $'"'"'kernel-core\t\t6.12.9-200.fc41'"'"' "$state/list"'

# ---------- installing ----------

answer 0 "linux 7.3.5.arch1-1 -> 7.3.6.arch1-1" "firefox 133.0-1 -> 134.0-1"
bash "$tool" check --quiet
: > "$asked"
bash "$tool" install
check "pacman -Syu --noconfirm, through pkexec" 'asked_for "pacman -Syu --noconfirm"'
check "what pacman printed is in the log" 'grep -q '"'"'upgrading firefox...'"'"' "$state/log"'
check "checked again afterwards: up to date" '[ "$(value count)" = 0 ] && [ "$(value state)" = idle ]'
check "the installation is noted" '[ -n "$(value installed)" ]'
check "the kernel was updated: a restart is asked for" '[ "$(value restart)" = yes ] && [ "$(value restart_boot)" = "$(cat /proc/sys/kernel/random/boot_id)" ]'
check "notified that a restart finishes it, naming the package" 'asked_for "Restart the computer to finish the update of linux."'
check "  which the status keeps" '[ "$(value restart_for)" = linux ]'
check "no bar left behind" '[ -z "$(value done)" ] && [ -z "$(value total)" ]'

# the bar while it goes: the status at each line of the package manager
progress() { # manager, lines...: "done/total current" after each line
	local m=$1
	shift
	(
		STATE=$state
		declare -A S
		. <(sed -n '/^read_status()/,/^}/p; /^set_status()/,/^}/p; /^follow()/,/^}/p' "$tool")
		printf '%s\n' "$@" | follow "$m" 2
		read_status
		echo "${S[done]}/${S[total]} ${S[current]}"
	)
}
check "pacman: counted from its lines, the total from Packages (3)" \
	'[ "$(progress pacman "Packages (3) a b c" "installing libnew..." "upgrading linux..." "upgrading firefox...")" = "3/3 firefox" ]'
check "pacman with a terminal: its own counter" \
	'[ "$(progress pacman "(4/9) upgrading mesa                [####]")" = "4/9 mesa" ]'
check "apt: the total from upgraded and newly installed" \
	'[ "$(progress apt "2 upgraded, 1 newly installed, 0 to remove and 0 not upgraded." "Setting up libnew (1.0) ..." "Setting up firefox:amd64 (134.0) ...")" = "2/3 firefox" ]'
check "apt: more than counted does not go past the end" \
	'[ "$(progress apt "Setting up a (1)" "Setting up b (1)" "Setting up c (1)")" = "3/3 c" ]'
check "dnf: its counter" \
	'[ "$(progress dnf "  Upgrading        : firefox-134.0-1.fc41.x86_64          3/12")" = "3/12 firefox-134.0-1.fc41.x86_64" ]'
check "dnf5: its counter" \
	'[ "$(progress dnf "[ 5/14] Upgrading firefox-0:134.0-1.fc41.x86_64  100% |")" = "5/14 firefox-0:134.0-1.fc41.x86_64" ]'

# headers alone want no restart
answer 0 "linux-headers 7.3.5.arch1-1 -> 7.3.6.arch1-1"
bash "$tool" check --quiet
sed -i '/^restart_boot=/d' "$state/status"
bash "$tool" install
check "the kernel headers alone: no restart asked for" '[ -z "$(value restart_boot)" ]'

# the firmware wants one too; one asked for since this start keeps its packages
answer 0 "linux-firmware 20261019-1 -> 20261124-1"
bash "$tool" check --quiet
printf 'restart_boot=%s\nrestart_for=systemd\n' "$(cat /proc/sys/kernel/random/boot_id)" >> "$state/status"
bash "$tool" install
check "the firmware: a restart asked for, the one before kept" '[ "$(value restart_for)" = systemd,linux-firmware ]'

answer 0 "firefox 133.0-1 -> 134.0-1"
bash "$tool" check --quiet
touch "$work/pkexec.dismiss"
bash "$tool" install
check "password not given: nothing done, no error" '[ "$(value state)" = idle ] && grep -q '"'"'message=Not installed: the password was not given'"'"' "$state/status"'
rm "$work/pkexec.dismiss"
touch "$work/pacman.fail"
bash "$tool" install
check "a failed installation is an error, with pacman's reason" '[ "$(value state)" = error ] && grep -q '"'"'message=error: failed to commit transaction'"'"' "$state/status"'
check "notified of the failure" 'asked_for "The updates could not be installed"'
rm "$work/pacman.fail"

# ---------- the package cache ----------

head -c 3000 /dev/zero > "$work/cache/firefox-133.0-1-x86_64.pkg.tar.zst"
: > "$asked"
bash "$tool" clean
check "cleaning keeps two versions, none of removed packages" 'asked_for "paccache -rk2" && asked_for "paccache -ruk0"'
check "the cache size after cleaning" '[ "$(value cache)" -lt 3000 ]'
bash "$tool" weekly on
check "weekly on: paccache.timer enabled" 'asked_for "systemctl enable --now paccache.timer"'
check "weekly on in the status" '[ "$(value weekly)" = on ]'
bash "$tool" weekly off
check "weekly off: disabled again" 'asked_for "systemctl disable --now paccache.timer" && [ "$(value weekly)" = off ]'

# ---------- stopped half way ----------

answer 2
sed -i 's/^state=.*/state=installing/' "$state/status"
echo "done=1" >> "$state/status"
bash "$tool" check --quiet
check "a stopped installation is not believed: idle again, without its bar" '[ "$(value state)" = idle ] && [ -z "$(value done)" ]'
sed -i 's/^state=.*/state=checking/' "$state/status"
bash "$tool" weekly off
check "nor a stopped check" '[ "$(value state)" = idle ]'

# ---------- installing by themselves ----------

answer 0 "firefox 133.0-1 -> 134.0-1"
: > "$asked"
bash "$tool" check --quiet
check "off: a check installs nothing" '! asked_for "pacman -Syu" && [ "$(value count)" = 1 ]'
check "status says it is off" 'bash "$tool" status | grep -qx auto_install=off'
bash "$auto_tool" >/dev/null 2>&1
rc=$?
check "the helper without the password does nothing while it is off" '[ $rc != 0 ] && ! asked_for "pacman -Syu"'
touch "$work/pkexec.dismiss"
bash "$tool" auto on
check "switching it on without the password: still off" '[ ! -e "$work/etc/updates-auto" ] && grep -q "message=Not changed" "$state/status"'
rm "$work/pkexec.dismiss"
bash "$tool" auto on
check "switched on through the root helper" '[ -e "$work/etc/updates-auto" ] && bash "$tool" status | grep -qx auto_install=on'
: > "$asked"
bash "$tool" check
check "on: a check that finds updates installs them" 'asked_for "pacman -Syu --noconfirm"'
check "  and checks again afterwards, once" '[ "$(value count)" = 0 ] && [ "$(grep -c "pacman -Syu" "$asked")" = 1 ]'
check "  and says it did so by itself" 'asked_for "Updates installed by themselves"'
: > "$asked"
answer 2
bash "$tool" check
check "on, nothing to update: nothing installed" '! asked_for "pacman -Syu"'

# polkit not letting it: not tried again for the same updates, for new ones yes
answer 0 "firefox 133.0-1 -> 134.0-1"
touch "$work/pkexec.dismiss"
bash "$tool" check --quiet
check "not allowed: no error, the updates stay, it says why" '[ "$(value state)" = idle ] && [ "$(value count)" = 1 ] && grep -q "message=Not installed by themselves" "$state/status"'
rm "$work/pkexec.dismiss"
: > "$asked"
bash "$tool" check --quiet
check "  not tried again by itself for the same updates" '! asked_for "pacman -Syu"'
answer 0 "firefox 133.0-1 -> 134.0-1" "mesa 26.0-1 -> 26.1-1"
bash "$tool" check --quiet
check "  but for new ones" 'asked_for "pacman -Syu"'
# a failed one likewise
answer 0 "firefox 133.0-1 -> 134.0-1"
touch "$work/pacman.fail"
bash "$tool" check --quiet
: > "$asked"
bash "$tool" check --quiet
check "a failed automatic installation is not repeated for the same updates" '! asked_for "pacman -Syu"'
rm "$work/pacman.fail"
bash "$tool" install
check "Install updates by hand still installs them" 'asked_for "pacman -Syu"'
bash "$tool" auto off
check "switched off again" '[ ! -e "$work/etc/updates-auto" ] && bash "$tool" status | grep -qx auto_install=off'

# ---------- tileWin itself ----------

# tilewin-update: "check" says what $work/tw.* say; "auto" (root, through the auto
# helper) installs the release: $work/tw.auto-rc is how it ends (3: no archive)
echo 1.14 > "$work/tw.installed"
echo 1.14 > "$work/tw.release"
stub tilewin-update "echo \"tilewin-update \$*\" >> '$asked'
case \$1 in
check)
	echo \"installed \$(cat '$work/tw.installed')\"
	[ -e '$work/tw.managed' ] && echo 'managed yes'
	echo \"release \$(cat '$work/tw.release')\"
	;;
auto)
	rc=\$(cat '$work/tw.auto-rc' 2>/dev/null || echo 0)
	[ \"\$rc\" = 0 ] && cp '$work/tw.release' '$work/tw.installed'
	[ \"\$rc\" = 1 ] && echo 'tilewin-update: could not download the archive'
	exit \$rc
	;;
esac"
stub tilewinmsg "echo \"tilewinmsg \$*\" >> '$asked'"
tw() { TILEWIN_UPDATES_TILEWIN=$bin/tilewin-update TILEWIN_UPDATES_TILEWIN_UPDATE=$bin/tilewin-update \
	bash "$tool" "$@"; }
answer 2
: > "$asked"
tw check
check "tileWin up to date: nothing said" '[ "$(value tilewin_new)" = no ] && [ "$(value tilewin_release)" = 1.14 ] && [ "$(notifications)" = 0 ]'
echo 1.15 > "$work/tw.release"
tw check
check "a newer release of tileWin: notified once" '[ "$(value tilewin_new)" = yes ] && asked_for "tileWin 1.15 is available" && [ "$(notifications)" = 1 ]'
check "  and not installed while automatic installing is off" '! asked_for "tilewin-update auto"'
tw check
check "  not notified of the same release again" '[ "$(notifications)" = 1 ]'
echo 1.13 > "$work/tw.release"
tw check
check "an older release than what is installed (built from newer source) is no update" '[ "$(value tilewin_new)" = no ]'
echo 1.15 > "$work/tw.release"
touch "$work/tw.managed"
: > "$asked"
TILEWIN_UPDATES_TILEWIN=$bin/tilewin-update bash "$tool" auto on
tw check
check "installed by a package manager: left to it" '! asked_for "tilewin-update auto" && [ "$(value tilewin_managed)" = yes ]'
rm "$work/tw.managed"

# installed by themselves: tileWin too, then restarted
: > "$asked"
tw check
check "on: a newer release of tileWin is installed by itself, through the auto helper" 'asked_for "tilewin-update auto"'
check "  then tileWin is restarted, the windows staying open" 'asked_for "tilewinmsg restart"'
check "  and says it did so" 'asked_for "tileWin updated by itself" && [ "$(value tilewin_new)" = no ] && [ "$(value tilewin_installed)" = 1.15 ]'
check "  done, idle" '[ "$(value state)" = idle ] && [ -z "$(value current)" ]'
: > "$asked"
tw check
check "  up to date then: not installed again" '! asked_for "tilewin-update auto"'
# a release without an archive for this computer: left for building by hand, said once
echo 1.16 > "$work/tw.release"
echo 3 > "$work/tw.auto-rc"
: > "$asked"
tw check --quiet
check "a release that has to be built is not built by itself, and it says so" 'asked_for "tilewin-update auto" && ! asked_for "tilewinmsg restart" && grep -q "message=tileWin 1.16 has no ready-made archive" "$state/status"'
: > "$asked"
tw check
check "  not tried again for that release" '! asked_for "tilewin-update auto" && [ "$(notifications)" = 0 ]'
# a failure: its reason, not tried again for that release, for a newer one yes
echo 1.17 > "$work/tw.release"
echo 1 > "$work/tw.auto-rc"
: > "$asked"
tw check
check "a failed installation of tileWin says why" 'grep -q "message=tileWin 1.17 could not be installed by itself: tilewin-update: could not download" "$state/status"'
: > "$asked"
tw check
check "  and is not tried again for that release" '! asked_for "tilewin-update auto"'
echo 1.18 > "$work/tw.release"
rm -f "$work/tw.auto-rc"
tw check
check "  but for a newer one" 'asked_for "tilewin-update auto" && [ "$(value tilewin_installed)" = 1.18 ]'
# the auto helper: "tilewin" and nothing else
TILEWIN_UPDATES_TILEWIN_UPDATE=$bin/tilewin-update bash "$auto_tool" anything >/dev/null 2>&1
rc=$?
check "the auto helper takes nothing but tilewin" '[ $rc = 2 ]'
bash "$tool" auto off
TILEWIN_UPDATES_TILEWIN_UPDATE=$bin/tilewin-update bash "$auto_tool" tilewin >/dev/null 2>&1
rc=$?
check "  and installs no tileWin either while it is off" '[ $rc != 0 ]'

# ---------- the root helper and the lock ----------

TILEWIN_UPDATES_TEST_PATH=$bin bash "$root_tool" rm -rf / >/dev/null 2>&1
rc=$?
check "the root helper refuses what it does not know" '[ $rc = 2 ]'
TILEWIN_UPDATES_TEST_PATH=$bin bash "$root_tool" weekly sometimes >/dev/null 2>&1
rc=$?
check "weekly takes only on or off" '[ $rc != 0 ]'
(
	exec 9> "$state/lock"
	flock 9
	bash "$tool" check 2>&1 | grep -q 'already at work'
) && ok "a second one at the same time does nothing" || fail "a second one at the same time does nothing"

echo
if [ $failures -gt 0 ]; then
	echo "$failures failed"
	exit 1
fi
echo "all passed"
