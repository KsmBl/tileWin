#!/bin/bash
# tilewin-sleep-unstick, which cuts off the FUSE file systems that stopped
# answering before the computer sleeps, with a fusectl, a mountinfo, umount and
# systemctl of its own: nothing of this computer is read or changed.
#
#  - a connection whose requests are never answered is aborted, its mount
#    (with a space in its name) taken away lazily, and its gvfs started again
#    for its user after the sleep
#  - a connection that answers one request while it is watched, one with
#    nothing waiting and one that is not a gvfs are left as they are
#  - with nothing waiting it returns at once; without fusectl it does nothing
#
# usage: sleep_unstick.sh <tilewin-sleep-unstick>
set -u

tool=$1
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
failures=0
fail() {
	echo "FAIL: $1"
	failures=$((failures + 1))
}
ok() { echo "ok   $1"; }
check() { # description, condition
	if eval "$2"; then ok "$1"; else fail "$1"; fi
}

me=$(id -u)
myname=$(id -un)
ctl=$work/connections
mkdir -p "$ctl" "$work/bin"
conn() { # number, waiting
	mkdir -p "$ctl/$1"
	echo "$2" > "$ctl/$1/waiting"
	: > "$ctl/$1/abort"
}
cat > "$work/mountinfo" <<EOF
24 1 259:2 / / rw,relatime shared:1 - ext4 /dev/root rw
40 24 0:40 / /run/user/$me/gvfs rw,nosuid,nodev,relatime shared:2 - fuse.gvfsd-fuse gvfsd-fuse rw,user_id=$me,group_id=$me
41 24 0:41 / /run/user/$me/doc rw,nosuid,nodev,relatime shared:3 - fuse.portal portal rw,user_id=$me,group_id=$me
42 24 0:42 / /mnt/far\040away rw,relatime shared:4 - fuse.sshfs host:/ rw,user_id=$me,group_id=$me
43 24 0:43 / /mnt/stuck\040share rw,relatime shared:5 - fuse.sshfs other:/ rw,user_id=$me,group_id=$me
EOF
cat > "$work/bin/umount" <<EOF
#!/bin/sh
echo "\$*" >> "$work/umount.log"
EOF
cat > "$work/bin/systemctl" <<EOF
#!/bin/sh
echo "\$*" >> "$work/systemctl.log"
EOF
chmod +x "$work/bin/"*

run() { # pre|post
	TILEWIN_FUSECTL=$ctl TILEWIN_MOUNTINFO=$work/mountinfo TILEWIN_SLEEP_STATE=$work/state \
		TILEWIN_FUSE_WAIT_S=1 TILEWIN_FUSE_STEP_S=0.1 \
		TILEWIN_UMOUNT=$work/bin/umount TILEWIN_SYSTEMCTL=$work/bin/systemctl \
		bash "$tool" "$1" > "$work/out" 2>&1
}

# ---- nothing waiting: back at once, nothing done
conn 40 0
conn 41 0
start=$(date +%s%N)
run pre
took=$((($(date +%s%N) - start) / 1000000))
check "with nothing waiting it is back at once ($took ms)" '[ "$took" -lt 500 ]'
check "with nothing waiting nothing is aborted" '[ ! -s "$ctl/40/abort" ] && [ ! -s "$ctl/41/abort" ]'
check "with nothing waiting nothing is taken away" '[ ! -e "$work/umount.log" ]'

# ---- 40 gvfs hung, 41 nothing waiting, 42 answers once, 43 sshfs hung
conn 40 22
conn 41 0
conn 42 3
conn 43 5
(sleep 0.35; echo 2 > "$ctl/42/waiting") &
run pre
wait
check "the hung gvfs is aborted" '[ "$(cat "$ctl/40/abort")" = 1 ]'
check "the hung sshfs is aborted" '[ "$(cat "$ctl/43/abort")" = 1 ]'
check "the one with nothing waiting is left alone" '[ ! -s "$ctl/41/abort" ]'
check "the one that answered is left alone" '[ ! -s "$ctl/42/abort" ]'
check "the gvfs mount is taken away lazily" 'grep -qx -- "-l /run/user/$me/gvfs" "$work/umount.log"'
check "the mount with a space in its name too" 'grep -qx -- "-l /mnt/stuck share" "$work/umount.log"'
check "nothing else is taken away" '[ "$(wc -l < "$work/umount.log")" = 2 ]'
check "the journal is told which and why" 'grep -q "/run/user/$me/gvfs (fuse.gvfsd-fuse): 22 requests unanswered" "$work/out"'
check "the gvfs to start again is remembered" '[ "$(cat "$work/state/gvfs")" = "$me" ]'
check "nothing is started before the sleep" '[ ! -e "$work/systemctl.log" ]'

run post
check "after the sleep the gvfs of its user is started again" \
	'grep -qx -- "--user -M $myname@ --no-block restart gvfs-daemon.service" "$work/systemctl.log"'
check "and it is forgotten" '[ ! -e "$work/state/gvfs" ]'
run post
check "a second time nothing is started" '[ "$(wc -l < "$work/systemctl.log")" = 1 ]'

# ---- a hung sshfs alone: no gvfs to start again
rm -f "$work/umount.log" "$work/systemctl.log"
conn 40 0
conn 42 0
conn 43 4
run pre
run post
check "a hung sshfs alone starts no gvfs" '[ ! -e "$work/systemctl.log" ]'

# ---- no fusectl, and a wrong command
TILEWIN_FUSECTL=$work/none TILEWIN_MOUNTINFO=$work/mountinfo bash "$tool" pre > "$work/out" 2>&1
status=$?
check "without fusectl it does nothing and succeeds" '[ $status = 0 ] && [ ! -s "$work/out" ]'
bash "$tool" sideways > /dev/null 2>&1
status=$?
check "an unknown command is refused" '[ $status = 2 ]'

if [ "$failures" -gt 0 ]; then
	echo "$failures check(s) failed"
	exit 1
fi
echo "all checks passed"
