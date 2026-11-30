#!/bin/bash
# tilewin-kernel and tilewin-kernel-root, the two scripts behind the Kernel
# page, on a kernel tree of their own: a Makefile that does what the targets
# of Linux do to .config, and scripts/config. The root helper works in a
# directory of its own (TILEWIN_KERNEL_ROOT) with stand-ins for mkinitcpio,
# depmod, efibootmgr (a pretend NVRAM), the GRUB tools, systemctl and kexec,
# which write down what they were asked.
#
#  - the releases: newest first, the long-term branches marked; the drivers in
#    use that a kernel built here would miss
#  - a build: the download checked against sha256sums.asc, the profiles, the
#    compression of the kernel and its modules, live patching, the name
#    VERSION-tilewinN, the modules and DKMS files collected; a download that
#    does not match fails; cancelling; deleting
#  - putting a kernel on where GRUB lists unified kernel images: the image on
#    the EFI partition, the modules marked as ours, grub.cfg, grubenv, the
#    kernel of the distribution and the boot order untouched; booting it once
#    through BootNext; loading it with kexec; taking it off again
#  - refusing: a folder that is not ours, the running kernel, an EFI partition
#    that is too full (and nothing left behind), a tool not on the list
#  - GRUB without UKIs: grub.cfg made anew only when grub-script-check passes
#    it, grub-reboot for booting once; systemd-boot's one-shot entry
#
# usage: kernel_tools.sh <tilewin-kernel> <tilewin-kernel-root> <source dir>
set -u

tool=$1
root_tool=$2
source_dir=$3
# lsdiff: patchutils, for the live fixes
for needed in python3 xz tar sha256sum flock lsdiff; do
	if ! command -v "$needed" >/dev/null 2>&1; then
		echo "$needed is not installed: skipping"
		exit 77
	fi
done

work=$(mktemp -d)
# KERNEL_TEST_KEEP=1 keeps the files, to look into a failure
[ -n "${KERNEL_TEST_KEEP:-}" ] && echo "files in $work" || trap 'rm -rf "$work"' EXIT
failures=0
fail() {
	echo "FAIL: $1"
	failures=$((failures + 1))
}
ok() { echo "ok   $1"; }
check() { # description, command...
	local what=$1
	shift
	if "$@"; then ok "$what"; else fail "$what"; fi
}

export HOME=$work/home XDG_DATA_HOME=$work/home/data XDG_CACHE_HOME=$work/home/cache
mkdir -p "$HOME"
store=$XDG_DATA_HOME/tileWin/kernels

# ---------- a kernel tree of our own ----------

mk_tree() { # version dir
	local v=$1 t=$2/linux-$1
	[[ $v == *.*.* ]] || v=$v.0 # what the Makefile of 9.10 says: SUBLEVEL = 0
	mkdir -p "$t/scripts" "$t/arch/x86/include" "$t/include/linux"
	cat > "$t/Kconfig" <<'EOF'
config FOO_DRIVER
	tristate "Foo"

config FOO_TEST
	tristate "Foo test"

config BAR_BOOL
	bool "Bar"

menuconfig MD
	bool "Multiple devices"

config DM_INTEGRITY
	tristate "Integrity target"

config BLK_DEV_NVME
	tristate "NVM Express"
EOF
	echo '/* header */' > "$t/include/linux/foo.h"
	# what the fixes of kernel.org change: built (an object beside it) or not
	mkdir -p "$t/fs" "$t/drivers"
	echo one > "$t/fs/a.c"; [ "$v" = 9.9.1 ] && echo fixed1 >> "$t/fs/a.c"
	echo two > "$t/fs/b.c"
	echo four > "$t/fs/c.c"
	echo five > "$t/fs/d.c"
	echo six > "$t/fs/e.c"
	{ echo 'static const struct x special_table_funcs = {};'; seq 1 12; echo seven; } > "$t/fs/f.c"
	printf 'mod-objs := e.o \\\n\tother.o\nobj-y += mod.o\n' > "$t/fs/Makefile"
	echo three > "$t/drivers/unbuilt.c"
	mkdir -p "$t/Documentation"; echo doc > "$t/Documentation/x.txt"
	touch "$t/fs/a.o" "$t/fs/b.o" "$t/fs/c.o" "$t/fs/d.o" "$t/fs/e.o" "$t/fs/f.o"
	cat > "$t/scripts/config" <<'EOF'
#!/bin/bash
file=.config
put() { sed -i "/^CONFIG_$1=/d; /^# CONFIG_$1 is not set$/d" "$file"; echo "$2" >> "$file"; }
while [ $# -gt 0 ]; do
	case $1 in
	--file) file=$2; shift 2 ;;
	--enable) put "$2" "CONFIG_$2=y"; shift 2 ;;
	--module) put "$2" "CONFIG_$2=m"; shift 2 ;;
	--disable) put "$2" "# CONFIG_$2 is not set"; shift 2 ;;
	--set-str) put "$2" "CONFIG_$2=\"$3\""; shift 3 ;;
	*) shift ;;
	esac
done
EOF
	chmod +x "$t/scripts/config"
	cat > "$t/allmod.sh" <<'EOF'
#!/bin/bash
# every tristate a module, unless the allconfig file says otherwise
for s in $(awk '/^config/ { s = $2 } /tristate/ { print s }' Kconfig); do
	line=$(grep -E "^(CONFIG_$s=|# CONFIG_$s is not set)" "$KCONFIG_ALLCONFIG" | tail -n 1)
	[ -n "$line" ] || line="CONFIG_$s=m"
	sed -i "/^CONFIG_$s=/d; /^# CONFIG_$s is not set$/d" .config
	echo "$line" >> .config
done
EOF
	chmod +x "$t/allmod.sh"
	mkdir -p "$t/scripts/livepatch"
	cat > "$t/scripts/livepatch/klp-build" <<'KLP'
#!/bin/bash
# a patch with "broken" in it does not build, as one that touches data would
# not, and the error names its file
out= patches=()
[ -n "${TW_KLP_CALLS:-}" ] && echo "klp-build $*" >> "$TW_KLP_CALLS"
while [ $# -gt 0 ]; do
	case $1 in
	-o) out=$2; shift 2 ;;
	-j|-S) shift 2 ;;
	-T) mkdir -p klp-tmp/1-orig; touch klp-tmp/1-orig/.complete; shift ;;
	--no-replace) shift ;;
	*) patches+=("$1"); shift ;;
	esac
done
[ -f .config ] || { echo "error: not a kernel tree"; exit 1; }
# a build that fails without naming a file (TW_KLP_FAIL)
[ -n "${TW_KLP_FAIL:-}" ] && { echo "error: klp-build: patched kernel build failed"; exit 1; }
for patch in "${patches[@]}"; do
	if grep -q broken "$patch"; then
		f=$(sed -n 's|^+++ b/||p' "$patch" | head -n 1)
		echo "${f:-x.c}:1:1: error: changed data: cannot be patched live"
		exit 1
	fi
	# one that needs what a file left out had: the linker names it with the whole path
	if grep -q needsgone "$patch"; then
		f=$(sed -n 's|^+++ b/||p' "$patch" | head -n 1)
		echo "/usr/bin/ld: vmlinux.o: in function \`x':"
		echo "$PWD/$f:3:(.text.x+0x10): undefined reference to \`gone'"
		echo "error: klp-build: patched kernel build failed"
		exit 1
	fi
	# one the compiler names by a detour through another folder, as amdgpu does
	if grep -q detour "$patch"; then
		f=$(sed -n 's|^+++ b/||p' "$patch" | head -n 1)
		d=$(dirname "$f")
		echo "$d/sub/../$(basename "$f"):5:3: error: implicit declaration of function"
		echo "make[6]: *** [scripts/Makefile.build:290: $d/sub/../$(basename "${f%.c}").o] Error 1"
		echo "error: klp-build: patched kernel build failed"
		exit 1
	fi
done
# built: objtool compares each changed object, and klp-build stops at the first it
# refuses, leaving them all compared: one whose changed data objtool names, in a
# module of files from other folders, and one of a module made of several files,
# named by the module's object
rm -rf klp-tmp/3-checksum-orig klp-tmp/3-checksum-patched
for patch in "${patches[@]}"; do
	o=
	grep -q symdata "$patch" && o=drivers/big/big.o d="changed data: special_table_funcs"
	grep -q moddata "$patch" && o=fs/mod.o d="changed data: __mod_device_table__x"
	[ -n "$o" ] || continue
	mkdir -p "klp-tmp/3-checksum-orig/$(dirname "$o")" "klp-tmp/3-checksum-patched/$(dirname "$o")"
	echo ok > "klp-tmp/3-checksum-orig/$o"
	echo "$d" > "klp-tmp/3-checksum-patched/$o"
done
if [ -d klp-tmp/3-checksum-patched ]; then
	for f in $(cd klp-tmp/3-checksum-patched && find . -name '*.o' | sed 's|^\./||' | sort); do
		(cd klp-tmp/3-checksum-orig && ../../tools/objtool/objtool klp diff "$f" \
			"$PWD/../3-checksum-patched/$f" /dev/null) ||
			{ echo "error: klp-build: objtool klp diff failed"; exit 1; }
	done
fi
echo "livepatch module" > "$out"
KLP
	mkdir -p "$t/tools/objtool"
	cat > "$t/tools/objtool/objtool" <<'OBJTOOL'
#!/bin/bash
# klp diff orig patched out: refuses what changed data
[ "$1 $2" = "klp diff" ] || exit 2
if grep -q "changed data" "$4"; then
	echo "$3: error: objtool: $(cat "$4")" >&2
	exit 1
fi
OBJTOOL
	chmod +x "$t/tools/objtool/objtool"
	chmod +x "$t/scripts/livepatch/klp-build"
	cat > "$t/Makefile" <<EOF
.PHONY: olddefconfig localmodconfig allmodconfig syncconfig kernelrelease bzImage modules modules_install
olddefconfig:
	@true
syncconfig:
	@mkdir -p include/config && grep '^CONFIG_' .config > include/config/auto.conf || true
localmodconfig:
	@cp "\$(LSMOD)" $work/home/cache/tileWin/kernel/lsmod-used && ./scripts/config --disable UNUSED_DRIVER
allmodconfig:
	@./allmod.sh
kernelrelease:
	@echo $v\$\$(sed -n 's/^CONFIG_LOCALVERSION="\(.*\)"/\1/p' include/config/auto.conf 2>/dev/null)
bzImage:
	@echo "  CC      init/main.o"; mkdir -p arch/x86/boot; echo kernel-$v > arch/x86/boot/bzImage
	@echo map > System.map; touch Module.symvers
	@[ -z "\$\$TW_FAKE_SLOW" ] || sleep 60
modules:
	@echo "  CC [M]  drivers/foo.o"
modules_install:
	@d=\$(INSTALL_MOD_PATH)/lib/modules/\$\$(\$(MAKE) -s kernelrelease); mkdir -p \$\$d/kernel; \\
		echo ko > \$\$d/kernel/foo.ko; ln -sfn /nowhere \$\$d/build; ln -sfn /nowhere \$\$d/source
EOF
}

mirror=$work/mirror
mkdir -p "$mirror/v9.x" "$mirror/v8.x" "$work/trees"
mk_tree 9.9.1 "$work/trees"
mk_tree 9.10 "$work/trees"
(cd "$work/trees" && tar -cJf "$mirror/v9.x/linux-9.9.1.tar.xz" linux-9.9.1 &&
	tar -cJf "$mirror/v9.x/linux-9.10.tar.xz" linux-9.10)
(cd "$mirror/v9.x" && sha256sum linux-9.9.1.tar.xz linux-9.10.tar.xz > sha256sums.asc &&
	echo "0000000000000000000000000000000000000000000000000000000000000000  linux-9.9.tar.xz" >> sha256sums.asc)
cp "$mirror/v9.x/linux-9.9.1.tar.xz" "$mirror/v9.x/linux-9.9.tar.xz" # a broken checksum
for f in linux-9.10.tar.xz linux-9.9.1.tar.xz linux-9.9.tar.xz linux-9.8.5.tar.xz; do
	echo "<a href=\"$f\">$f</a>"
done > "$mirror/v9.x/index.html"
echo '<a href="linux-8.1.2.tar.xz">linux-8.1.2.tar.xz</a>' > "$mirror/v8.x/index.html"
cat > "$work/releases.json" <<'EOF'
{"latest_stable": {"version": "9.9.1"}, "releases": [
 {"moniker": "stable", "version": "9.9.1", "iseol": false, "source": null},
 {"moniker": "longterm", "version": "8.1.2", "iseol": false, "source": null},
 {"moniker": "linux-next", "version": "next-1", "iseol": false, "source": null}]}
EOF
# the index pages are fetched as v9.x/, which is a folder here
mkdir -p "$work/bin"
cat > "$work/bin/curl" <<EOF
#!/bin/bash
out= url=
while [ \$# -gt 0 ]; do
	case \$1 in -o) out=\$2; shift 2 ;; --) url=\$2; shift 2 ;; -*) shift ;; *) url=\$1; shift ;; esac
done
path=\${url#file://}
path=\${path/#http:\/\/mirror.test/$mirror}
[ -d "\$path" ] && path=\$path/index.html
cp "\$path" "\$out"
EOF
chmod +x "$work/bin/curl"
# programs the check wants that this computer may not have
for t in make gcc ld bc flex bison perl openssl cpio xz zstd gzip curl python3 tar pahole lz4 lzop; do
	command -v "$t" >/dev/null 2>&1 || { printf '#!/bin/sh\nexit 0\n' > "$work/bin/$t"; chmod +x "$work/bin/$t"; }
done
mkdir -p "$work/include/openssl"
touch "$work/include/libelf.h" "$work/include/openssl/ssl.h"
export PATH="$work/bin:$PATH"
export TILEWIN_KERNEL_MIRROR=http://mirror.test TILEWIN_KERNEL_RELEASES=file://$work/releases.json
export TILEWIN_KERNEL_ORIGIN=http://mirror.test # (never kernel.org itself)
export TILEWIN_KERNEL_FRAGMENTS=$source_dir/kernel TILEWIN_KERNEL_INCLUDE=$work/include
export TILEWIN_KERNEL_JOBS=2 TILEWIN_KERNEL_NEED_GB=0 TILEWIN_KERNEL_LSMOD=$work/lsmod TILEWIN_KERNEL_CONFIG=$work/base.config
printf 'Module Size Used by\ndm_crypt 1 0\n' > "$work/lsmod"
# what the initramfs of the running kernel holds
echo dm_integrity > "$work/boot-modules"
export TILEWIN_KERNEL_BOOT_MODULES=$work/boot-modules TILEWIN_KERNEL_NO_BOOT_CHECK=1
cat > "$work/base.config" <<'EOF'
CONFIG_BAR_BOOL=y
# CONFIG_FOO_DRIVER is not set
# CONFIG_FOO_TEST is not set
CONFIG_UNUSED_DRIVER=m
CONFIG_KERNEL_GZIP=y
CONFIG_MODULE_COMPRESS=y
CONFIG_MODULE_COMPRESS_GZIP=y
# CONFIG_LIVEPATCH is not set
CONFIG_LOCALVERSION=""
EOF

K() { bash "$tool" "$@"; }

# ---------- the releases ----------

got=$(K versions | tr '\t' '|' | tr '\n' ' ')
want="9.10| 9.9.1|stable, latest 9.9| 9.8.5| 8.1.2|longterm "
[ "$got" = "$want" ] && ok "the releases, newest first: $got" ||
	fail "the releases should be \"$want\", are \"$got\""
[ "$(K latest)" = 9.9.1 ] && ok "latest is 9.9.1" || fail "latest should be 9.9.1"
[ -z "$(K check zstd | grep -v ':optional$')" ] && ok "nothing missing for a build" ||
	fail "missing: $(K check zstd)"
got=$(TILEWIN_KERNEL_INCLUDE=$work/none K check lzo | cut -d: -f2 | tr '\n' ' ')
[[ $got == *libelf* && $got == *openssl* ]] && ok "missing headers are named with their packages" ||
	fail "the check missed the headers: $got"

# a driver of a package for the distribution's kernel, one of DKMS, one of Linux
mkdir -p "$work/sys/module/nvidia" "$work/sys/module/vboxdrv" "$work/sys/module/ext4"
echo OE > "$work/sys/module/nvidia/taint"
echo OE > "$work/sys/module/vboxdrv/taint"
echo > "$work/sys/module/ext4/taint"
printf '#!/bin/sh\ncase $2 in nvidia) echo /usr/lib/modules/x/extramodules/nvidia.ko.zst ;; *) echo /usr/lib/modules/x/updates/dkms/$2.ko.zst ;; esac\n' > "$work/bin/modinfo"
printf '#!/bin/sh\necho nvidia-open\n' > "$work/bin/pacman"
chmod +x "$work/bin/modinfo" "$work/bin/pacman"
got=$(TILEWIN_KERNEL_SYS=$work/sys K foreign | tr '\t\n' ': ')
[ "$got" = "nvidia:nvidia-open " ] && ok "the drivers a new kernel will not have: $got" ||
	fail "the drivers a new kernel will not have should be nvidia of nvidia-open, are \"$got\""
rm "$work/bin/modinfo" "$work/bin/pacman"

# the programs of this computer as Debian has them: no pacman, mkinitcpio or
# dracut, and stand-ins for what Debian has in their place
mkdir -p "$work/debian-usr" "$work/debian-bin"
find /usr/bin /usr/sbin -maxdepth 1 ! -type d ! -name pacman ! -name mkinitcpio ! -name dracut \
	! -name mkinitramfs ! -name ukify ! -name apt-get ! -name dpkg-query -print0 2>/dev/null |
	xargs -0 ln -sft "$work/debian-usr" 2>/dev/null
printf '#!/bin/sh\necho /usr/lib/modules/x/updates/nvidia-current.ko.xz\n' > "$work/debian-bin/modinfo"
# dpkg lists the file below /lib, from before /usr was merged
printf '#!/bin/sh\ncase $2 in /lib/*) echo "nvidia-kernel-support:amd64: $2" ;; *) exit 1 ;; esac\n' \
	> "$work/debian-bin/dpkg-query"
chmod +x "$work/debian-bin"/*
got=$(PATH="$work/debian-bin:$work/debian-usr" TILEWIN_KERNEL_SYS=$work/sys K foreign | sed -n 1p | tr '\t' ':')
[ "$got" = "nvidia:nvidia-kernel-support" ] && ok "on Debian dpkg names the package of a driver: $got" ||
	fail "on Debian the package of nvidia should be nvidia-kernel-support, is \"$got\""
rm "$work/debian-bin"/*

# ---------- the modules this computer used ----------

printf 'Module Size Used by\ndm_crypt 1 0\nusb_storage 1 0\n' > "$work/lsmod"
K record-modules
printf 'Module Size Used by\ndm_crypt 1 0\n' > "$work/lsmod"
K record-modules
check "the modules seen are kept, also once they are gone" test "$(K seen | cut -f1)" = 2

# ---------- building ----------

has() { grep -qx -- "$2" "$store/$1/config"; }
K build latest device zstd on > "$work/out" 2>&1
k1=9.9.1-tilewin1
check "a build of the latest release is $k1, built" test "$(cat "$store/$k1/state" 2>/dev/null)" = built
check "  live patching is on" has $k1 CONFIG_LIVEPATCH=y
check "  the kernel is zstd compressed" has $k1 CONFIG_KERNEL_ZSTD=y
check "  and no longer gzip" has $k1 "# CONFIG_KERNEL_GZIP is not set"
check "  the modules are zstd compressed" has $k1 CONFIG_MODULE_COMPRESS_ZSTD=y
check "  it is called -tilewin1" has $k1 'CONFIG_LOCALVERSION="-tilewin1"'
check "  only what is in use (localmodconfig)" has $k1 "# CONFIG_UNUSED_DRIVER is not set"
check "  and what the initramfs needs, loaded or not" grep -qx "dm_integrity 0 0" "$XDG_CACHE_HOME/tileWin/kernel/lsmod-used"
check "  and what was loaded before (usb_storage)" grep -qx "usb_storage 0 0" "$XDG_CACHE_HOME/tileWin/kernel/lsmod-used"
check "  not for this processor only" has $k1 "# CONFIG_X86_NATIVE_CPU is not set"
check "  klp-build can make livepatches for it" grep -qx klp=yes "$store/$k1/info"
check "  and what it takes to start a computer" has $k1 CONFIG_DM_INTEGRITY=m
check "  an option that is a bool is switched on, not made a module" has $k1 CONFIG_MD=y
check "  kexec stays possible" has $k1 CONFIG_KEXEC_FILE=y
check "  the modules are collected" test -f "$store/$k1/modules/lib/modules/$k1/kernel/foo.ko"
check "  without links into the build tree" test ! -e "$store/$k1/modules/lib/modules/$k1/build" -a ! -L "$store/$k1/modules/lib/modules/$k1/build"
check "  the files for DKMS are kept" test -f "$store/$k1/headers/include/linux/foo.h" -a -f "$store/$k1/headers/Kconfig"
check "  with live patching its build tree is kept, for klp-build" test -d "$XDG_CACHE_HOME/tileWin/kernel/build/$k1"
check "  the info names its profile" grep -qx profile=device "$store/$k1/info"

K build 9.9.1 portable xz off on > "$work/out" 2>&1
k2=9.9.1-tilewin2
check "a second build is $k2" test "$(cat "$store/$k2/state" 2>/dev/null)" = built
check "  common hardware is added (NVMe)" has $k2 CONFIG_BLK_DEV_NVME=m
check "  xz for the kernel and its modules" has $k2 CONFIG_MODULE_COMPRESS_XZ=y
check "  live patching is off" has $k2 "# CONFIG_LIVEPATCH is not set"
check "  for this processor only" has $k2 CONFIG_X86_NATIVE_CPU=y
check "  and it says so" grep -qx native=on "$store/$k2/info"
check "  without live patching its build tree goes" test ! -e "$XDG_CACHE_HOME/tileWin/kernel/build/$k2"

# ---------- live fixes ----------

printf 'fix\n' > "$work/Fix-The-Crash.patch"
K patch-build $k1 "$work/Fix-The-Crash.patch" > "$work/out" 2>&1
check "a patch becomes a livepatch module, named after its file" test -s "$store/$k1/livepatches/fix_the_crash.ko"
check "  listed as built" test "$(K livepatches $k1 | cut -f1,2 | tr '\t' :)" = "fix_the_crash:built"
printf 'broken\n' > "$work/data.patch"
K patch-build $k1 "$work/data.patch" > "$work/out" 2>&1
check "a patch klp-build cannot take fails, and says why" \
	grep -q "changed data" "$store/$k1/livepatches/data.progress"
K patch-build $k2 "$work/Fix-The-Crash.patch" > "$work/out" 2>&1
check "a kernel without its build tree cannot be fixed live" grep -q "keeps no build tree" "$work/out"

# the fixes of kernel.org: 9.9 to 9.9.1 and to 9.9.3, as kernel.org has them
mkdir -p "$work/stable/a/fs" "$work/stable/a/drivers" "$work/stable/a/include/linux" \
	"$work/stable/a/Documentation"
(
	cd "$work/stable"
	echo one > a/fs/a.c; echo two > a/fs/b.c; echo three > a/drivers/unbuilt.c; echo four > a/fs/c.c
	echo five > a/fs/d.c; echo six > a/fs/e.c; { echo 'static const struct x special_table_funcs = {};'; seq 1 12; echo seven; } > a/fs/f.c
	echo '/* header */' > a/include/linux/foo.h; echo doc > a/Documentation/x.txt
	cp -a a b1; echo fixed1 >> b1/fs/a.c
	cp -a a b3; printf 'fixed1\nfixed3\n' >> b3/fs/a.c; echo broken >> b3/fs/b.c
	echo detour >> b3/fs/c.c; echo needsgone >> b3/fs/d.c; echo moddata >> b3/fs/e.c
	echo symdata >> b3/fs/f.c # (changes what the table holds, not a line of it)
	echo fixed > b3/drivers/unbuilt.c; echo '/* fixed */' >> b3/include/linux/foo.h
	echo fixed >> b3/Documentation/x.txt
	mv a linux-9.9 && mv b1 linux-9.9.1 && mv b3 linux-9.9.3
	diff -urN linux-9.9 linux-9.9.1 | xz > "$mirror/v9.x/patch-9.9.1.xz"
	diff -urN linux-9.9 linux-9.9.3 | xz > "$mirror/v9.x/patch-9.9.3.xz"
)
cp "$mirror/v9.x/sha256sums.asc" "$work/sums-before"
(cd "$mirror/v9.x" && sha256sum patch-9.9.1.xz >> sha256sums.asc)
K security-build $k1 > "$work/out" 2>&1
check "without a newer release of its series there is nothing to fix" grep -q "no fixes for it yet" "$work/out"
(cd "$mirror/v9.x" && sha256sum patch-9.9.3.xz >> sha256sums.asc)
export TW_KLP_CALLS=$work/klp-calls
: > "$TW_KLP_CALLS"
K security-build $k1 > "$work/out" 2>&1
lp=$store/$k1/livepatches
check "the fixes of kernel.org become a livepatch module, also for a kernel that does not run" \
	test -s "$lp/security_9_9_3.ko" -a "$(cat "$lp/security_9_9_3.state" 2>/dev/null)" = built
check "  what the kernel lacks of them goes in" grep -q "^klp-build .* --no-replace .*/1.patch" "$TW_KLP_CALLS"
check "  only that: what 9.9.1 had already is not in it" \
	bash -c "grep -qx '+fixed3' '$lp/security_9_9_3.patch' && ! grep -q '^+fixed1' '$lp/security_9_9_3.patch'"
check "  a file klp-build refuses is left out, and the rest goes in again" \
	test "$(grep -c . "$TW_KLP_CALLS")" = 5
check "  what objtool refuses of every module is learned in one round" \
	grep -q "Asking objtool what else it refuses" "$lp/security_9_9_3.log"
check "  without building the kernel without them once more" grep -q -- "-S 2" "$TW_KLP_CALLS"
check "  the file it refused is listed" grep -q "^fs/b.c	klp-build: " "$lp/security_9_9_3.left"
check "  also one whose changed data objtool names, wherever its file is" \
	grep -q "^fs/f.c	klp-build: " "$lp/security_9_9_3.left"
check "  also one of a module objtool names by the module's object" \
	grep -q "^fs/e.c	klp-build: " "$lp/security_9_9_3.left"
check "  also one the linker cannot link, which it names by its whole path" \
	grep -q "^fs/d.c	klp-build: " "$lp/security_9_9_3.left"
check "  also one the compiler names by a detour through another folder" \
	grep -q "^fs/c.c	klp-build: " "$lp/security_9_9_3.left"
check "  and a header" grep -q "^include/linux/foo.h	a header" "$lp/security_9_9_3.left"
check "  but not what is not built into it, nor the documentation" \
	bash -c "! grep -qE 'unbuilt|Documentation' '$lp/security_9_9_3.left'"
check "  and the list says how many" grep -q "1 files live; 6 need a restart" "$lp/security_9_9_3.progress"
check "  its work is gone, and klp-build's" \
	test ! -e "$lp/security_9_9_3.work" -a ! -e "$XDG_CACHE_HOME/tileWin/kernel/build/$k1/klp-tmp"
K security-build $k1 > "$work/out" 2>&1
check "made once" grep -q "made already" "$work/out"
unset TW_KLP_CALLS
check "  listed as built, not at start" test "$(K livepatches $k1 | grep '^security' | cut -f1,2,4 | tr '\t' :)" = "security_9_9_3:built:no"
K security-build $k2 > "$work/out" 2>&1
check "a kernel without its build tree gets no fixes live" grep -q "keeps no build tree" "$work/out"

K build 9.9.1 full lz4 off > "$work/out" 2>&1
k3=9.9.1-tilewin3
check "an \"everything\" build" test "$(cat "$store/$k3/state" 2>/dev/null)" = built
check "  builds the drivers the running kernel leaves off" has $k3 CONFIG_FOO_DRIVER=m
check "  but not the tests" has $k3 "# CONFIG_FOO_TEST is not set"
check "  lz4 leaves the modules uncompressed" has $k3 "# CONFIG_MODULE_COMPRESS is not set"

K build 9.10 device zstd off > "$work/out" 2>&1
check "a release without a third number is called 9.10.0-tilewin1, as its Makefile says" \
	test "$(cat "$store/9.10.0-tilewin1/state" 2>/dev/null)" = built
K delete 9.10.0-tilewin1

K build 9.10 device zstd off off mycustomname > "$work/out" 2>&1
check "a kernel can have a name of its own" \
	test "$(cat "$store/9.10.0-mycustomname/state" 2>/dev/null)" = built
check "  which uname -r gives" grep -qx 'CONFIG_LOCALVERSION="-mycustomname"' "$store/9.10.0-mycustomname/config"
check "  and the list shows" bash -c "bash '$tool' list | cut -f1 | grep -qx 9.10.0-mycustomname"
K build 9.10 device zstd off off mycustomname > "$work/out" 2>&1
check "a name taken already is refused" grep -q "already" "$work/out"
K build 9.10 device zstd off off 'bad/name' > "$work/out" 2>&1
check "a name with a slash in it is refused" grep -q "A name is" "$work/out"
check "  and builds nothing" test ! -e "$store/9.10.0-bad"
K delete 9.10.0-mycustomname

K build 9.9 running zstd off > "$work/out" 2>&1
check "a download that does not match its checksum fails" \
	grep -q "does not match" "$store/9.9.0-tilewin1/progress"
check "  and is not kept" test ! -e "$XDG_CACHE_HOME/tileWin/kernel/src/linux-9.9.tar.xz"

# a release whose checksum kernel.org has not listed yet: the download is kept,
# and once the list has it, it builds
mk_tree 9.11 "$work/trees"
(cd "$work/trees" && tar -cJf "$mirror/v9.x/linux-9.11.tar.xz" linux-9.11)
TILEWIN_KERNEL_SUMS_TRIES=2 TILEWIN_KERNEL_SUMS_WAIT=0 K build 9.11 device zstd off > "$work/out" 2>&1
check "a checksum not listed yet does not count as a wrong download" \
	grep -q "has not listed the checksum" "$store/9.11.0-tilewin1/progress"
check "  and the download is kept" test -s "$XDG_CACHE_HOME/tileWin/kernel/src/linux-9.11.tar.xz"
K delete 9.11.0-tilewin1
(cd "$mirror/v9.x" && sha256sum linux-9.11.tar.xz >> sha256sums.asc)
K build 9.11 device zstd off > "$work/out" 2>&1
check "  once it is listed, it builds" test "$(cat "$store/9.11.0-tilewin1/state" 2>/dev/null)" = built
K delete 9.11.0-tilewin1
check "bad arguments are refused" bash -c "! bash '$tool' build 9.9.1 nonsense zstd on 2>/dev/null"

TW_FAKE_SLOW=1 K build 9.9.1 device zstd off > "$work/out" 2>&1 &
for _ in $(seq 50); do
	grep -q Compiling "$store/9.9.1-tilewin4/progress" 2>/dev/null && break
	sleep 0.2
done
check "a second build at the same time is refused" bash -c "! bash '$tool' build 9.9.1 device zstd off 2>/dev/null"
K cancel
wait
check "a build can be cancelled" test "$(cat "$store/9.9.1-tilewin4/state" 2>/dev/null)" = cancelled
got=$(K list | cut -f1,2 | sort | tr '\t\n' ': ')
check "the list names them all with their state" test "$got" = "$(printf '%s\n' 9.9.0-tilewin1:failed 9.9.1-tilewin1:built 9.9.1-tilewin2:built 9.9.1-tilewin3:built 9.9.1-tilewin4:cancelled | sort | tr '\n' ' ')"
K delete 9.9.1-tilewin4
check "a built kernel can be deleted" test ! -e "$store/9.9.1-tilewin4"

# ---------- putting it on: GRUB with UKIs ----------

sb=$work/root
esp=$sb/boot
mkdir -p "$esp/EFI/Linux" "$esp/grub" "$sb/etc/kernel" "$sb/usr/lib/modules/7.0.0-arch1" \
	"$sb/sys/firmware/efi/efivars" "$sb/sys/class/block/fakedisk1" "$sb/proc/sys/kernel" "$sb/var/tmp" "$sb/etc/default" \
	"$work/rbin"
echo distro > "$esp/EFI/Linux/arch-linux.efi"
printf 'set default=saved\nuki\n' > "$esp/grub/grub.cfg"
echo grubenv > "$esp/grub/grubenv"
echo 'NAME="Arch Linux"
PRETTY_NAME="Arch Linux"
ID=arch' > "$sb/etc/os-release"
echo "cryptdevice=UUID=x:cryptlvm root=/dev/vg/root rw quiet" > "$sb/etc/kernel/cmdline"
echo 0 > "$sb/proc/sys/kernel/kexec_load_disabled"
echo 1 > "$sb/sys/class/block/fakedisk1/partition"
loaderinfo() { printf '\x06\x00\x00\x00'; printf '%s\0' "$1" | iconv -f UTF-8 -t UTF-16LE; }
loaderinfo "GRUB 2.16" > "$sb/sys/firmware/efi/efivars/LoaderInfo-4a67b082-0a4c-41cf-b6c7-440b29bb8c4f"
calls=$work/calls
nvram=$work/nvram
printf 'order=0000\nnext=\n0000=GRUB\n' > "$nvram"
for t in depmod dkms systemctl kexec bootctl grub-reboot lsblk; do
	cat > "$work/rbin/$t" <<EOF
#!/bin/bash
echo "$t \$*" >> $calls
case "$t \$1" in
"bootctl --print-esp-path") exit 1 ;;
"systemctl is-enabled"|"systemctl is-active") [ -e $work/timer-off ] && exit 1 ;;
"lsblk "*) echo fakedisk ;;
esac
exit 0
EOF
done
cat > "$work/rbin/findmnt" <<EOF
#!/bin/bash
echo /dev/fakedisk1
EOF
cat > "$work/rbin/mkinitcpio" <<EOF
#!/bin/bash
echo "mkinitcpio \$*" >> $calls
while [ \$# -gt 0 ]; do
	case \$1 in
	-g) echo initramfs > "\$2"; shift 2 ;;
	-U) head -c \${TW_UKI_SIZE:-1000} /dev/zero > "\$2"; shift 2 ;;
	--osrelease) cp "\$2" $work/osrelease-used; shift 2 ;;
	*) shift ;;
	esac
done
EOF
cat > "$work/rbin/efibootmgr" <<EOF
#!/bin/bash
# a pretend NVRAM: order=, next= and NUM=LABEL lines
echo "efibootmgr \$*" >> $calls
f=$nvram
get() { sed -n "s/^\$1=//p" "\$f"; }
case \${1:-} in
"")
	echo "BootCurrent: 0000"
	echo "BootOrder: \$(get order)"
	[ -n "\$(get next)" ] && echo "BootNext: \$(get next)"
	grep -E '^[0-9A-F]{4}=' "\$f" | while IFS== read -r n l; do printf 'Boot%s* %s\tHD(1,GPT)/x\n' "\$n" "\$l"; done
	;;
-C)
	label= ; while [ \$# -gt 0 ]; do [ "\$1" = -L ] && label=\$2; shift; done
	n=\$(printf '%04X' \$(( \$(grep -cE '^[0-9A-F]{4}=' "\$f") )))
	echo "\$n=\$label" >> "\$f"
	[ -n "\${TW_FIRMWARE_REORDERS:-}" ] && sed -i "s/^order=.*/order=\$n,\$(get order)/" "\$f"
	;;
-b) sed -i "/^\$2=/d" "\$f" ;;
-n) sed -i "s/^next=.*/next=\$2/" "\$f" ;;
-N) sed -i "s/^next=.*/next=/" "\$f" ;;
-o) sed -i "s/^order=.*/order=\$2/" "\$f" ;;
esac
exit 0
EOF
chmod +x "$work/rbin"/*
export TILEWIN_KERNEL_ROOT=$sb TILEWIN_KERNEL_ESP=$esp TILEWIN_KERNEL_RUNNING=7.0.0-arch1
export TILEWIN_KERNEL_PATH="$work/rbin:/usr/bin:/bin" PKEXEC_UID=$(id -u)
R() { bash "$root_tool" "$@"; }
sums() { sha256sum "$esp/grub/grub.cfg" "$esp/grub/grubenv" "$esp/EFI/Linux/arch-linux.efi" | cut -d' ' -f1; }
before=$(sums)

check "info: GRUB with UKIs, booted once through BootNext" bash -c "bash '$root_tool' info | grep -qx method=uki,bootnext"
check "  Secure Boot is off" bash -c "bash '$root_tool' info | grep -qx secureboot=off"
printf '\x06\x00\x00\x00\x01' > "$sb/sys/firmware/efi/efivars/SecureBoot-8be4df61-93ca-11d2-aa0d-00e098032b8c"
check "  or on" bash -c "bash '$root_tool' info | grep -qx secureboot=on"
rm "$sb/sys/firmware/efi/efivars/SecureBoot-8be4df61-93ca-11d2-aa0d-00e098032b8c"
: > "$calls"
R install $k1 "$store" > "$work/out" 2>&1
check "install puts the UKI on the EFI partition" test -s "$esp/EFI/Linux/tilewin-$k1.efi"
check "  the modules, marked as ours" test -f "$sb/usr/lib/modules/$k1/.tilewin-kernel" -a -f "$sb/usr/lib/modules/$k1/kernel/foo.ko"
check "  with the kernel, the initramfs for kexec and the DKMS files" \
	test -f "$sb/usr/lib/modules/$k1/vmlinuz" -a -f "$sb/usr/lib/modules/$k1/initramfs-tilewin.img" -a -f "$sb/usr/lib/modules/$k1/build/include/linux/foo.h"
check "  depmod and DKMS ran for it" grep -q "^depmod .*$k1" "$calls"
check "  the image is made with its compression" grep -q -- "-z zstd" "$calls"
check "  and names itself in the boot menu" grep -q 'PRETTY_NAME="Arch Linux (tileWin kernel 9.9.1-tilewin1)"' "$work/osrelease-used"
check "  grub.cfg, grubenv and the distribution's kernel are untouched" test "$(sums)" = "$before"
check "  no file is left half written" bash -c "! ls '$esp/EFI/Linux/'*.new '$sb/usr/lib/modules/'.*.new 2>/dev/null | grep -q ."
check "  the firmware's boot entries are untouched" grep -qx 'order=0000' "$nvram"
check "putting it on twice is refused" bash -c "! bash '$root_tool' install $k1 '$store' 2>/dev/null"

: > "$calls"
R boot $k1 > "$work/out" 2>&1
num=$(sed -n "s/^\([0-9A-F]\{4\}\)=tileWin $k1$/\1/p" "$nvram")
check "boot makes a firmware entry for the UKI" test -n "$num"
check "  points BootNext at it" test -n "$num" -a -n "$(grep -x "next=$num" "$nvram")"
check "  leaves the boot order as it was" grep -qx 'order=0000' "$nvram"
check "  and restarts" grep -qx "systemctl reboot" "$calls"
R boot $k1 > "$work/out" 2>&1
check "booting again takes the same entry" test "$(grep -c "=tileWin $k1$" "$nvram")" = 1
TW_FIRMWARE_REORDERS=1 R boot $k2 "$store" > "$work/out" 2>&1
check "boot with the store puts a kernel on first" test -s "$esp/EFI/Linux/tilewin-$k2.efi"
check "  a firmware that puts the new entry in the boot order gets it taken out again" grep -qx 'order=0000' "$nvram"

: > "$calls"
R load $k1 > "$work/out" 2>&1
check "load starts it with kexec, with the distribution's command line" \
	grep -q "^kexec -s -l $sb/usr/lib/modules/$k1/vmlinuz --initrd=$sb/usr/lib/modules/$k1/initramfs-tilewin.img --command-line=cryptdevice=UUID=x:cryptlvm root=/dev/vg/root rw quiet$" "$calls"
check "  and systemctl kexec" grep -qx "systemctl kexec" "$calls"
# the programs of this computer without kexec, should it have one
mkdir -p "$work/nokexec"
find /usr/bin -maxdepth 1 ! -name kexec ! -name bin -print0 | xargs -0 ln -st "$work/nokexec" 2>/dev/null
find "$work/rbin" -maxdepth 1 -type f ! -name kexec -print0 | xargs -0 ln -sft "$work/nokexec"
TILEWIN_KERNEL_PATH=$work/nokexec R load $k1 > "$work/out" 2>&1
check "load without kexec-tools says so" grep -q "install kexec-tools" "$work/out"

TILEWIN_KERNEL_RUNNING=$k1 R remove $k1 > "$work/out" 2>&1
check "the running kernel is not taken off" test -f "$sb/usr/lib/modules/$k1/.tilewin-kernel"
mkdir -p "$sb/usr/lib/modules/9.9.1-tilewin7"
R remove 9.9.1-tilewin7 > "$work/out" 2>&1
check "a modules folder that is not ours stays" test -d "$sb/usr/lib/modules/9.9.1-tilewin7"
R remove 7.0.0-arch1 > "$work/out" 2>&1
check "the distribution's kernel cannot be named" test -d "$sb/usr/lib/modules/7.0.0-arch1"
R remove $k1 > "$work/out" 2>&1
check "remove takes the UKI off" test ! -e "$esp/EFI/Linux/tilewin-$k1.efi"
check "  the modules" test ! -e "$sb/usr/lib/modules/$k1"
check "  and its firmware entry" bash -c "! grep -q '=tileWin $k1$' '$nvram'"
R remove $k2 > /dev/null 2>&1
check "  a BootNext pointing at an entry taken off goes too" grep -qx 'next=' "$nvram"
check "  but nothing else" test "$(sums)" = "$before" -a -n "$(grep -x 'order=0000' "$nvram")"

# an EFI partition with 20 MB free
printf '#!/bin/bash\necho "Filesystem 1024-blocks Used Available Capacity Mounted on"\necho "/dev/fakedisk1 1000000 979520 20480 98%% /boot"\n' \
	> "$work/rbin/df"
chmod +x "$work/rbin/df"
TW_UKI_SIZE=$((8 * 1024 * 1024)) R install $k1 "$store" > "$work/out" 2>&1
check "a full EFI partition is refused" grep -q "not enough room" "$work/out"
check "  and nothing is left behind" bash -c "[ ! -e '$sb/usr/lib/modules/$k1' ] && ! ls '$esp/EFI/Linux/' | grep -q tilewin"
rm "$work/rbin/df"
check "only build tools are installed" bash -c "bash '$root_tool' tools rm 2>&1 | grep -q 'not a build tool'"

# ---------- live fixes and the scheduler, as root ----------

mkdir -p "$sb/sys/kernel/livepatch"
cat > "$work/rbin/insmod" <<INSMOD
#!/bin/bash
echo "insmod \$*" >> $calls
d=$sb/sys/kernel/livepatch/\$(basename "\$1" .ko)
mkdir -p "\$d"; echo 1 > "\$d/enabled"; echo 0 > "\$d/transition"
INSMOD
cat > "$work/rbin/rmmod" <<RMMOD
#!/bin/bash
echo "rmmod \$*" >> $calls
rm -rf "$sb/sys/kernel/livepatch/\$1"
RMMOD
printf '#!/bin/sh\nexit 0\n' > "$work/rbin/scx_lavd"
chmod +x "$work/rbin"/*
R livepatch-apply $k1 fix_the_crash "$store" > "$work/out" 2>&1
check "a livepatch only goes into the kernel it was made for" grep -q "is not running" "$work/out"
: > "$calls"
TILEWIN_KERNEL_RUNNING=$k1 R livepatch-apply $k1 fix_the_crash "$store" > "$work/out" 2>&1
check "applying one loads it into the running kernel" grep -q "^insmod .*livepatch_fix_the_crash.ko" "$calls"
check "  from a copy of root's own, gone again" bash -c "! ls '$sb/run/tilewin-kernel/' 2>/dev/null | grep -q ."
TILEWIN_KERNEL_RUNNING=$k1 R livepatch-apply $k1 fix_the_crash "$store" > "$work/out" 2>&1
check "  once" grep -q "applied already" "$work/out"
R livepatch-undo fix_the_crash > "$work/out" 2>&1
check "undoing it unloads it" grep -qx "rmmod livepatch_fix_the_crash" "$calls"
check "  and it is gone from the kernel" test ! -e "$sb/sys/kernel/livepatch/livepatch_fix_the_crash"
R livepatch-apply $k1 '../x' "$store" > "$work/out" 2>&1
check "a livepatch name with a path in it is refused" grep -q "not a livepatch" "$work/out"

mkdir -p "$sb/sys/kernel/livepatch/livepatch_security_9_9_2"
echo 0 > "$sb/sys/kernel/livepatch/livepatch_security_9_9_2/transition"
: > "$calls"
TILEWIN_KERNEL_RUNNING=$k1 R livepatch-apply $k1 security_9_9_3 "$store" > "$work/out" 2>&1
check "the newer fixes of kernel.org take the place of the older" \
	grep -qx "rmmod livepatch_security_9_9_2" "$calls"
check "  once they are in" bash -c "grep -n . '$calls' | grep -q '^1:insmod .*security_9_9_3'"
R livepatch-undo security_9_9_3 > /dev/null 2>&1
R livepatch-start $k1 security_9_9_3 "$store" on > "$work/out" 2>&1
check "a fix is set for every start only of a kernel on the computer" grep -q "not on the computer" "$work/out"
mkdir -p "$sb/usr/lib/modules/$k1" && echo "method=uki" > "$sb/usr/lib/modules/$k1/.tilewin-kernel"
: > "$calls"
R livepatch-start $k1 security_9_9_3 "$store" on > "$work/out" 2>&1
check "  then it goes into its modules, running or not" test -f "$sb/usr/lib/modules/$k1/livepatch/livepatch_security_9_9_3.ko"
check "  and the service that applies it is on" grep -qx "systemctl enable tilewin-kernel-livepatch.service" "$calls"
check "  which the list says" test "$(TILEWIN_KERNEL_MODULES=$sb/usr/lib/modules K livepatches $k1 | grep '^security' | cut -f4)" = yes
R livepatch-boot > "$work/out" 2>&1
check "at the start of another kernel nothing is applied" bash -c "! grep -q '^insmod' '$calls'"
TILEWIN_KERNEL_RUNNING=$k1 R livepatch-boot > "$work/out" 2>&1
check "at its own start it is" grep -q "^insmod .*/livepatch/livepatch_security_9_9_3.ko" "$calls"
R livepatch-start $k1 security_9_9_3 "$store" off > "$work/out" 2>&1
check "  and no more once taken off the start" test ! -e "$sb/usr/lib/modules/$k1/livepatch"
rm -rf "$sb/usr/lib/modules/$k1" "$sb/sys/kernel/livepatch"/*

: > "$calls"
R scheduler-default scx_lavd Gaming > "$work/out" 2>&1
check "the scheduler at start goes into scx_loader's config" grep -qx 'default_sched = "scx_lavd"' "$sb/etc/scx_loader/config.toml"
check "  in its mode" grep -qx 'default_mode = "Gaming"' "$sb/etc/scx_loader/config.toml"
check "  and scx_loader starts with the computer" grep -qx "systemctl enable scx_loader.service" "$calls"
R scheduler-default scx_nothere Auto > "$work/out" 2>&1
check "a scheduler that is not installed is refused" grep -q "not installed" "$work/out"
R scheduler-default none Auto > "$work/out" 2>&1
check "none takes the config away again" test ! -e "$sb/etc/scx_loader/config.toml"
printf 'default_sched = "scx_rusty"\n' > "$sb/etc/scx_loader/config.toml"
R scheduler-default scx_lavd Auto > "$work/out" 2>&1
check "a config written by hand stays as it is" grep -qx 'default_sched = "scx_rusty"' "$sb/etc/scx_loader/config.toml"
R scheduler-default none Auto > /dev/null 2>&1
check "  also by none" test -f "$sb/etc/scx_loader/config.toml"

# ---------- GRUB without UKIs ----------

printf 'menuentry "Arch" {\n linux /vmlinuz-linux\n}\n' > "$esp/grub/grub.cfg"
cat > "$work/rbin/grub-mkconfig" <<EOF
#!/bin/bash
echo "grub-mkconfig \$*" >> $calls
out=\$2
{
	echo "submenu 'Advanced' \\\$menuentry_id_option 'gnulinux-advanced-x' {"
	for k in $sb/boot/vmlinuz-*; do
		k=\${k##*/vmlinuz-}
		echo "	menuentry 'Linux \$k' \\\$menuentry_id_option 'gnulinux-\$k-advanced-x' {"
		echo "		linux /vmlinuz-\$k root=x"
		echo "	}"
	done
	echo "}"
	[ -n "\${TW_BROKEN_GRUB:-}" ] && echo "broken {"
} > "\$out"
exit 0
EOF
cat > "$work/rbin/grub-script-check" <<'EOF'
#!/bin/bash
! grep -q '^broken' "$1"
EOF
chmod +x "$work/rbin"/grub-*
mkdir -p "$sb/boot"
check "info: GRUB without UKIs" bash -c "bash '$root_tool' info | grep -qx method=grub,grub-reboot"
old=$(sha256sum "$esp/grub/grub.cfg")
TW_BROKEN_GRUB=1 R install $k1 "$store" > "$work/out" 2>&1
check "a grub.cfg with faults is not taken" test "$(sha256sum "$esp/grub/grub.cfg")" = "$old"
check "  and the kernel is not left half on" test ! -e "$sb/usr/lib/modules/$k1" -a ! -e "$sb/boot/vmlinuz-$k1"
R install $k1 "$store" > "$work/out" 2>&1
check "install puts vmlinuz and initramfs into /boot" test -f "$sb/boot/vmlinuz-$k1" -a -f "$sb/boot/initramfs-$k1.img"
check "  and a new grub.cfg lists it" grep -q "vmlinuz-$k1" "$esp/grub/grub.cfg"
check "  the old one is kept" test -f "$esp/grub/grub.cfg.tilewin-backup"
R boot $k1 > "$work/out" 2>&1
check "booting once needs GRUB_DEFAULT=saved" grep -q "GRUB_DEFAULT=saved" "$work/out"
echo 'GRUB_DEFAULT="saved"' > "$sb/etc/default/grub"
: > "$calls"
R boot $k1 > "$work/out" 2>&1
check "  then grub-reboot gets its entry" grep -qx "grub-reboot gnulinux-advanced-x>gnulinux-$k1-advanced-x" "$calls"
R remove $k1 > "$work/out" 2>&1
check "remove takes it out of /boot and grub.cfg" bash -c "[ ! -e '$sb/boot/vmlinuz-$k1' ] && ! grep -q 'vmlinuz-$k1' '$esp/grub/grub.cfg'"

# ---------- systemd-boot ----------

loaderinfo "systemd-boot 258" > "$sb/sys/firmware/efi/efivars/LoaderInfo-4a67b082-0a4c-41cf-b6c7-440b29bb8c4f"
: > "$calls"
R boot $k1 "$store" > "$work/out" 2>&1
check "systemd-boot: a UKI and its one-shot entry" grep -qx "bootctl set-oneshot tilewin-$k1.efi" "$calls"
check "  no firmware entry" bash -c "! grep -q '=tileWin $k1$' '$nvram'"

# ---------- Debian: initramfs-tools, ukify and apt ----------

R remove $k1 > /dev/null 2>&1
deb_path=$work/debian-bin:$work/debian-usr
find "$work/rbin" -maxdepth 1 -type f ! -name mkinitcpio -print0 | xargs -0 ln -sft "$work/debian-bin"
cat > "$work/debian-bin/mkinitramfs" <<EOF
#!/bin/bash
echo "mkinitramfs \$*" >> $calls
while [ \$# -gt 0 ]; do
	case \$1 in
	-o) echo initramfs > "\$2"; shift 2 ;;
	*) shift ;;
	esac
done
EOF
cat > "$work/debian-bin/ukify" <<EOF
#!/bin/bash
echo "ukify \$*" >> $calls
for a; do
	case \$a in
	--output=*) head -c 1000 /dev/zero > "\${a#--output=}" ;;
	--os-release=@*) cp "\${a#--os-release=@}" $work/osrelease-used ;;
	esac
done
EOF
# apt-get: its lists are too old until it is updated
cat > "$work/debian-bin/apt-get" <<EOF
#!/bin/bash
echo "apt-get \$*" >> $calls
case \$1 in
update) touch $work/apt-updated ;;
install) [ -e $work/apt-updated ] ;;
esac
EOF
chmod +x "$work/debian-bin"/*
DR() { TILEWIN_KERNEL_PATH=$deb_path bash "$root_tool" "$@"; }
check "info: initramfs-tools makes the initramfs on Debian" bash -c "TILEWIN_KERNEL_PATH='$deb_path' bash '$root_tool' info | grep -qx initramfs=mkinitramfs"
: > "$calls"
DR install $k1 "$store" > "$work/out" 2>&1
check "install with initramfs-tools: the initramfs with its compression" grep -q "^mkinitramfs -c zstd -o .* $k1$" "$calls"
check "  ukify puts the UKI together" test -s "$esp/EFI/Linux/tilewin-$k1.efi"
check "  of the kernel, the initramfs and the distribution's command line" \
	grep -q "^ukify build --linux=$sb/usr/lib/modules/$k1/vmlinuz --initrd=.* --cmdline=cryptdevice=UUID=x:cryptlvm root=/dev/vg/root rw quiet " "$calls"
check "  and names itself in the boot menu" grep -q "PRETTY_NAME=\"Arch Linux (tileWin kernel $k1)\"" "$work/osrelease-used"
DR remove $k1 > /dev/null 2>&1
rm "$work/debian-bin/ukify"
DR install $k1 "$store" > "$work/out" 2>&1
check "without ukify a UKI is refused, and says what to install" grep -q "systemd-ukify" "$work/out"
check "  and nothing is left behind" bash -c "[ ! -e '$sb/usr/lib/modules/$k1' ] && ! ls '$esp/EFI/Linux/' | grep -q tilewin"
rm "$work/debian-bin/mkinitramfs"
DR install $k1 "$store" > "$work/out" 2>&1
check "without any initramfs tool install says which would do" grep -q "None of mkinitcpio, dracut and initramfs-tools" "$work/out"

: > "$calls"
DR tools pahole xz libelf openssl python > "$work/out" 2>&1
check "tools on Debian: the packages by their Debian names" \
	grep -qx "apt-get install -y dwarves xz-utils libelf-dev openssl libssl-dev python3" "$calls"
check "  with the lists updated first when they are too old" \
	bash -c "grep -n . '$calls' | grep -qx '2:apt-get update'"
check "  then installed" test "$(grep -c '^apt-get install' "$calls")" = 2
DR tools scx-scheds > "$work/out" 2>&1
check "what Debian has no package of is said" grep -q "Debian has no package of scx-scheds" "$work/out"
check "  and not the build tools of another list" bash -c "TILEWIN_KERNEL_PATH='$deb_path' bash '$root_tool' tools rm 2>&1 | grep -q 'not a build tool'"

# ---------- the automatic updates ----------
#
# On systemd-boot, as the section before left it: switched on for this user,
# a kernel built in a store of their own and set to start once; at its start
# the fixes of kernel.org made and applied live, checked against the kernel's
# log; a new release built and set for the next start; a kernel that does not
# come up twice not started again; the old kernels taken off; on battery no
# build; switched off again. The builds run inline, without systemd.

R remove $k1 > /dev/null 2>&1
printf '#!/bin/bash\necho "pacman $*" >> %s\n' "$calls" > "$work/rbin/pacman"
cat > "$work/rbin/insmod" <<INSMOD
#!/bin/bash
echo "insmod \$*" >> $calls
d=$sb/sys/kernel/livepatch/\$(basename "\$1" .ko)
mkdir -p "\$d"; echo 1 > "\$d/enabled"; echo 0 > "\$d/transition"
# a full ring buffer: the oldest line goes for the new one
[ -n "\${TW_OOPS:-}" ] && sed -i 1d $work/dmesg && echo "[99999.123456] BUG: unable to handle page fault for address: 0" >> $work/dmesg
exit 0
INSMOD
chmod +x "$work/rbin"/*
# a full ring buffer: as many lines as before, the oldest gone, but with time stamps
for i in $(seq 20); do echo "[    $i.000000] an old line"; done > "$work/dmesg"
echo "50.0 100.0" > "$work/uptime"
export TILEWIN_KERNEL_UPTIME=$work/uptime
mkdir -p "$sb/var/lib" "$sb/home" "$sb/proc/sys/kernel/random" "$sb/sys/kernel/livepatch"
echo boot-1 > "$sb/proc/sys/kernel/random/boot_id"
# the builds run inline, with root's PATH: the stand-ins of the builds too
export TILEWIN_KERNEL_PATH="$work/rbin:$work/bin:/usr/bin:/bin"
export TILEWIN_KERNEL_TOOL=$tool TILEWIN_KERNEL_AUTO_INLINE=1 TILEWIN_KERNEL_SETTLE=0
export TILEWIN_KERNEL_NOTIFY=$work/notes TILEWIN_KERNEL_DMESG=$work/dmesg
auto=$sb/var/lib/tilewin/kernel-auto
status() { sed -n "s/^$1=//p" "$auto/status" 2>/dev/null; }
notes() { cat "$work/notes" 2>/dev/null; }

: > "$calls"
R auto-enable "$(id -un)" running off end > "$work/out" 2>&1
check "auto-enable writes what to build and for whom" \
	bash -c "grep -qx enabled=yes '$sb/etc/tilewin/kernel-auto.conf' && grep -qx profile=running '$sb/etc/tilewin/kernel-auto.conf'"
astore=$(sed -n 's/^store=//p' "$sb/etc/tilewin/kernel-auto.conf")
check "  a store of its own, where there is the most room" test -d "$astore/data" -a -d "$astore/gnupg"
check "  the builds get it through a drop-in" grep -qx "ReadWritePaths=$astore" "$sb/etc/systemd/system/tilewin-kernel-auto-build@.service.d/store.conf"
check "  the timer and the check at start are switched on" \
	grep -qx "systemctl enable tilewin-kernel-auto.timer tilewin-kernel-auto-boot.service" "$calls"
check "  nothing is downloaded or built now" bash -c "! grep -q 'start --no-block tilewin-kernel-auto' '$calls'"
sched=$sb/etc/systemd/system/tilewin-kernel-auto.timer.d/schedule.conf
check "  it runs every day at 03:00 by default" grep -qx "OnCalendar=\*-\*-\* 03:00:00" "$sched"
R auto-schedule wed 21:30 no > "$work/out" 2>&1
check "auto-schedule sets the day and the time" grep -qx "OnCalendar=Wed \*-\*-\* 21:30:00" "$sched"
check "  and whether a time missed is made up" grep -qx "Persistent=false" "$sched"
check "  and says so" grep -q "every Wednesday at 21:30" "$work/out"
R auto-schedule daily 25:00 yes > "$work/out" 2>&1
check "  a time that is none is refused" grep -q "not a time" "$work/out"
R auto-config when=fri time=06:15 catchup=yes battery=yes > "$work/out" 2>&1
check "auto-config sets several at once" bash -c "grep -qx 'OnCalendar=Fri \*-\*-\* 06:15:00' '$sched' && grep -qx battery=yes '$sb/etc/tilewin/kernel-auto.conf'"
R auto-config time=6pm > "$work/out" 2>&1
check "  and refuses what is none, writing nothing" bash -c "grep -q 'not a time' '$work/out' && grep -qx time=06:15 '$sb/etc/tilewin/kernel-auto.conf'"
R auto-config when=daily time=03:00 battery=no > /dev/null 2>&1
R auto-enable root running off end > "$work/out" 2>&1
check "  only for the user who asks" grep -q "only be switched on for yourself" "$work/out"

akernels=$astore/data/tileWin/kernels
: > "$calls"
R auto-run > "$work/out" 2>&1
a1=9.9.1-tilewin1
check "a run builds the newest stable release" test "$(cat "$akernels/$a1/state" 2>/dev/null)" = built
check "  marked as one of the updates" grep -qx auto=yes "$akernels/$a1/info"
check "  and says how far it got" grep -qx "phase=done" "$auto/build/kernel"
check "  puts it on the computer" test -f "$sb/usr/lib/modules/$a1/.tilewin-kernel"
check "  and sets it to start once" grep -qx "bootctl set-oneshot tilewin-$a1.efi" "$calls"
check "  the status names it for the next start" test "$(status next)" = "$a1"
check "  and the user is told" bash -c "grep -q 'New kernel ready' '$work/notes'"
check "  the distribution's kernel runs on without fixes" test -z "$(status fixes)"
check "  done: idle, with the time it looked" bash -c "[ '$(status state)' = idle ] && [ -n '$(status checked)' ]"

# a hibernation of the distribution's kernel: no kernel of ours starts after it
: > "$calls"
R sleep pre hibernate > "$work/out" 2>&1
check "before a hibernation of the distribution's kernel ours is not set any more" grep -qx 'bootctl set-oneshot ' "$calls"
check "  nor counted as missed, should the image not come back" test ! -e "$auto/armed"
R sleep post hibernate > "$work/out" 2>&1
check "  after it, it is set again" test "$(grep bootctl "$calls" | tail -n 1)" = "bootctl set-oneshot tilewin-$a1.efi"
check "  as before" test "$(cut -d' ' -f1 "$auto/armed")" = "$a1"

# a run stopped half way (Stop) leaves a build cancelled: the next run builds it again
echo cancelled > "$akernels/$a1/state"
TILEWIN_KERNEL_AUTO_MANUAL=1 R auto-run > "$work/out" 2>&1
check "\"Update now\" builds what was stopped again" test "$(cat "$akernels/$a1/state" 2>/dev/null)" = built
echo failed > "$akernels/$a1/state"
TILEWIN_KERNEL_AUTO_MANUAL=1 R auto-run > "$work/out" 2>&1
check "  and what failed, without waiting a day" test "$(cat "$akernels/$a1/state" 2>/dev/null)" = built

# the restart: the kernel came up
echo boot-2 > "$sb/proc/sys/kernel/random/boot_id"
: > "$calls"
TILEWIN_KERNEL_RUNNING=$a1 R auto-boot > "$work/out" 2>&1
check "at its start it is noted as started well" test "$(cat "$auto/good" 2>/dev/null)" = "$a1"
check "  and set to start once again" grep -qx "bootctl set-oneshot tilewin-$a1.efi" "$calls"
check "  nothing waits for the next start" test -z "$(status next)"
check "  the timer is left as it is" bash -c "! grep -q 'systemctl enable tilewin-kernel-auto.timer$' '$calls'"

# a timer whose link was lost while the updates are on is switched on again at the start
touch "$work/timer-off"
: > "$calls"
TILEWIN_KERNEL_RUNNING=$a1 R auto-boot > "$work/out" 2>&1
rm -f "$work/timer-off"
check "a timer found off at the start is switched on again" grep -qx "systemctl enable tilewin-kernel-auto.timer" "$calls"
check "  and started" grep -qx "systemctl start --no-block tilewin-kernel-auto.timer" "$calls"
check "  and the log says so" grep -q "The timer of the automatic updates was off" "$auto/log"

# fixes that cannot be made: the user is told once, not at every run that tries again
: > "$work/notes"
TW_KLP_FAIL=1 TILEWIN_KERNEL_RUNNING=$a1 R auto-run > "$work/out" 2>&1
check "fixes that cannot be made are told" \
	bash -c "grep -q '^normal	Kernel fixes could not be made' '$work/notes'"
check "  and the status says why" grep -q "^error=The fixes could not be made" "$auto/status"
TW_KLP_FAIL=1 TILEWIN_KERNEL_RUNNING=$a1 R auto-run > "$work/out" 2>&1
check "  once" test "$(grep -c 'Kernel fixes could not be made' "$work/notes")" = 1
rm -rf "$akernels/$a1/livepatches"/security_9_9_3*

# the fixes of kernel.org for it (9.9.3), with a kernel that complains at once
: > "$calls"
: > "$work/notes"
# the kernel's log is full: its oldest line goes for the new one
TW_OOPS=1 TILEWIN_KERNEL_RUNNING=$a1 R auto-run > "$work/out" 2>&1
check "the fixes are made for the running kernel" test "$(cat "$akernels/$a1/livepatches/security_9_9_3.state" 2>/dev/null)" = built
check "  applied" grep -q "^insmod .*livepatch_security_9_9_3.ko" "$calls"
check "  and taken out again when the kernel complains right after" grep -qx "rmmod livepatch_security_9_9_3" "$calls"
check "  not tried again" grep -qx security_9_9_3 "$auto/bad"
check "  and the user is told" bash -c "grep -q '^critical	Kernel fixes taken out again' '$work/notes'"
: > "$calls"
: > "$work/notes"
TILEWIN_KERNEL_RUNNING=$a1 R auto-run > "$work/out" 2>&1
check "  not even at the timer's next run" bash -c "! grep -q '^insmod' '$calls'"
echo "100000.0 100.0" > "$work/uptime" # later: the old complaint is past
TILEWIN_KERNEL_AUTO_MANUAL=1 TILEWIN_KERNEL_RUNNING=$a1 R auto-run > "$work/out" 2>&1
check "fixes the kernel takes well stay" test -d "$sb/sys/kernel/livepatch/livepatch_security_9_9_3"
check "  and are applied at every start of it" test -f "$sb/usr/lib/modules/$a1/livepatch/livepatch_security_9_9_3.ko"
check "  the status names them and what needs a restart" bash -c "[ '$(status fixes)' = 9.9.3 ] && [ '$(status fixes_left)' = 6 ]"
check "  and the user is told" bash -c "grep -q 'Kernel fixed without a restart' '$work/notes'"
cp "$auto/log" "$work/log.before"
TILEWIN_KERNEL_RUNNING=$a1 R auto-run > "$work/out" 2>&1
check "  once" test "$(grep -c 'Kernel fixed' "$work/notes")" = 1
check "the timer's run that finds nothing new leaves the log as it is" \
	cmp -s "$auto/log" "$work/log.before"
sed -i 's/^checked=.*/checked=1/' "$auto/status"
TILEWIN_KERNEL_AUTO_MANUAL=1 TILEWIN_KERNEL_RUNNING=$a1 R auto-run > "$work/out" 2>&1
check "\"Update now\" that finds nothing new says it looked" \
	bash -c "tail -n 1 '$auto/log' | grep -q 'Looked for a new kernel and fixes: nothing new'"
check "  with the time it looked" bash -c "[ '$(status checked)' -gt 1 ]"

# the check at the start leaves it to a run that goes on
exec 7> "$sb/run/tilewin-kernel-auto.lock"
flock 7
: > "$calls"
echo boot-1b > "$sb/proc/sys/kernel/random/boot_id"
TILEWIN_KERNEL_RUNNING=$a1 R auto-boot > "$work/out" 2>&1
check "the check at the start leaves it to a run that holds the lock" bash -c "! grep -q bootctl '$calls'"
TILEWIN_KERNEL_LOCK_WAIT=1 TILEWIN_KERNEL_RUNNING=$a1 R auto-run > "$work/out" 2>&1
check "  and a second run waits for it, then gives up" grep -q "running already" "$work/out"
exec 7>&-

# a new release of the series: built for the next start
mk_tree 9.9.4 "$work/trees"
(cd "$work/trees" && tar -cJf "$mirror/v9.x/linux-9.9.4.tar.xz" linux-9.9.4)
(cd "$mirror/v9.x" && sha256sum linux-9.9.4.tar.xz >> sha256sums.asc)
sed -i 's/"9.9.1"/"9.9.4"/g' "$work/releases.json"
rm -f "$XDG_CACHE_HOME/tileWin/kernel/releases.json" "$astore/cache/tileWin/kernel/releases.json"
: > "$calls"
: > "$work/notes"
TILEWIN_KERNEL_RUNNING=$a1 R auto-run > "$work/out" 2>&1
a2=9.9.4-tilewin1
check "a new release of the series is built" test "$(cat "$akernels/$a2/state" 2>/dev/null)" = built
check "  put on" test -f "$sb/usr/lib/modules/$a2/.tilewin-kernel"
check "  and set for the next start" grep -qx "bootctl set-oneshot tilewin-$a2.efi" "$calls"
check "  while the running one stays" test -f "$sb/usr/lib/modules/$a1/.tilewin-kernel"

# it does not come up, twice
echo boot-3 > "$sb/proc/sys/kernel/random/boot_id"
TILEWIN_KERNEL_RUNNING=$a1 R auto-boot > "$work/out" 2>&1
check "a start that missed it once sets it again" test "$(cut -d' ' -f1,3 "$auto/armed")" = "$a2 1"
echo boot-4 > "$sb/proc/sys/kernel/random/boot_id"
: > "$calls"
: > "$work/notes"
TILEWIN_KERNEL_RUNNING=$a1 R auto-boot > "$work/out" 2>&1
check "twice, and it is not started again" grep -qx "$a2" "$auto/failed"
check "  the kernel that runs is set instead" grep -qx "bootctl set-oneshot tilewin-$a1.efi" "$calls"
check "  and the user is told" bash -c "grep -q '^critical	New kernel did not start' '$work/notes'"

# the next release starts well: the old kernels go
mk_tree 9.9.5 "$work/trees"
(cd "$work/trees" && tar -cJf "$mirror/v9.x/linux-9.9.5.tar.xz" linux-9.9.5)
sed -i 's/"9.9.4"/"9.9.5"/g' "$work/releases.json"
rm -f "$astore/cache/tileWin/kernel/releases.json"
# out, but its checksum not listed yet: another look in an hour, and then it builds
TILEWIN_KERNEL_RETRY_LOG=$work/retries TILEWIN_KERNEL_SUMS_TRIES=1 TILEWIN_KERNEL_RUNNING=$a1 \
	R auto-run > "$work/out" 2>&1
check "a release whose checksum kernel.org has not listed yet is looked at again in an hour" \
	grep -qx "retry in 1h" "$work/retries"
(cd "$mirror/v9.x" && sha256sum linux-9.9.5.tar.xz >> sha256sums.asc)
TILEWIN_KERNEL_RUNNING=$a1 R auto-run > "$work/out" 2>&1
a3=9.9.5-tilewin1
check "the release after it is built and set" test "$(status next)" = "$a3"
check "  the one that did not start is taken off" test ! -e "$sb/usr/lib/modules/$a2" -a ! -e "$akernels/$a2"
echo boot-5 > "$sb/proc/sys/kernel/random/boot_id"
rm -rf "$sb/sys/kernel/livepatch"/* # a restart: the livepatches of the kernel before are gone
TILEWIN_KERNEL_RUNNING=$a3 R auto-boot > /dev/null 2>&1
TILEWIN_KERNEL_RUNNING=$a3 R auto-run > "$work/out" 2>&1
check "after a restart into it the fixes of the kernel before are not named" test -z "$(status fixes)"
check "once it started well, the one before is taken off and deleted, with its tree" \
	test ! -e "$sb/usr/lib/modules/$a1" -a ! -e "$akernels/$a1" -a ! -e "$astore/cache/tileWin/kernel/build/$a1"
check "  the running kernel stays" test -f "$sb/usr/lib/modules/$a3/.tilewin-kernel"
check "what was done is written down" grep -q "taken off" "$auto/log"

# the series ends: the newest series is built
mk_tree 9.10.2 "$work/trees"
(cd "$work/trees" && tar -cJf "$mirror/v9.x/linux-9.10.2.tar.xz" linux-9.10.2)
(cd "$mirror/v9.x" && sha256sum linux-9.10.2.tar.xz >> sha256sums.asc)
cat > "$work/releases.json" <<'EOF'
{"latest_stable": {"version": "9.10.2"}, "releases": [
 {"moniker": "stable", "version": "9.10.2", "iseol": false, "source": null},
 {"moniker": "stable", "version": "9.9.5", "iseol": true, "source": null}]}
EOF
rm -f "$astore/cache/tileWin/kernel/releases.json"
TILEWIN_KERNEL_RUNNING=$a3 R auto-run > "$work/out" 2>&1
check "at the end of the series the newest series is built" test "$(status next)" = 9.10.2-tilewin1

# a hibernation with a newer kernel set for the next start: it comes back in the running one
armed_before=$(cat "$auto/armed")
: > "$calls"
TILEWIN_KERNEL_RUNNING=$a3 R sleep pre suspend > "$work/out" 2>&1
check "suspending sets nothing" test ! -s "$calls"
TILEWIN_KERNEL_RUNNING=$a3 R sleep pre hibernate > "$work/out" 2>&1
check "before a hibernation the running kernel is set for the next start" \
	test "$(grep bootctl "$calls" | tail -n 1)" = "bootctl set-oneshot tilewin-$a3.efi"
check "  and counts as the kernel set, should the image not come back" test "$(cut -d' ' -f1 "$auto/armed")" = "$a3"
: > "$calls"
TILEWIN_KERNEL_RUNNING=$a3 R auto-run > "$work/out" 2>&1
check "  a run of the updates meanwhile sets no other" bash -c "! grep -q bootctl '$calls'"
TILEWIN_KERNEL_RUNNING=$a3 R sleep post hibernate > "$work/out" 2>&1
check "after it the new kernel is set again" \
	test "$(grep bootctl "$calls" | tail -n 1)" = "bootctl set-oneshot tilewin-9.10.2-tilewin1.efi"
check "  with what was known of its starts" test "$(cut -d' ' -f1,3 "$auto/armed")" = "$(cut -d' ' -f1,3 <<<"$armed_before")"
check "  and nothing is left of the hibernation" test ! -e "$sb/run/tilewin-kernel/hibernate"

# Stop while a kernel builds: the run and its build end, and say so
mk_tree 9.10.4 "$work/trees"
(cd "$work/trees" && tar -cJf "$mirror/v9.x/linux-9.10.4.tar.xz" linux-9.10.4)
(cd "$mirror/v9.x" && sha256sum linux-9.10.4.tar.xz >> sha256sums.asc)
sed -i 's/"9.10.2"/"9.10.4"/g' "$work/releases.json"
rm -f "$astore/cache/tileWin/kernel/releases.json"
: > "$calls"
TW_FAKE_SLOW=1 TILEWIN_KERNEL_RUNNING=$a3 bash "$root_tool" auto-run > "$work/out" 2>&1 &
runner=$!
# what systemctl stop does: SIGTERM to every process of the run
tree() { local c; for c in $(ps -o pid= --ppid "$1"); do tree "$c"; done; echo "$1"; }
for _ in $(seq 100); do
	grep -q "phase=compile" "$auto/build/kernel" 2>/dev/null && break
	sleep 0.1
done
kill -TERM $(tree "$runner") 2>/dev/null
wait "$runner" 2>/dev/null
for _ in $(seq 50); do
	[ "$(cat "$akernels/9.10.4-tilewin1/state" 2>/dev/null)" = cancelled ] && break
	sleep 0.1
done
check "Stop: the run says so in what was done" bash -c "tail -n 1 '$auto/log' | grep -q 'Stopped before it was done'"
check "  is idle again" test "$(status state)" = idle
check "  and stops the builds too" grep -q "^systemctl stop --no-block tilewin-kernel-auto-build@fixes.service" "$calls"
check "  the build is cancelled" test "$(cat "$akernels/9.10.4-tilewin1/state" 2>/dev/null)" = cancelled
TILEWIN_KERNEL_RUNNING=$a3 R auto-run > "$work/out" 2>&1
check "  and the next run builds it again" test "$(cat "$akernels/9.10.4-tilewin1/state" 2>/dev/null)" = built

# on battery: no build
mkdir -p "$sb/sys/class/power_supply/BAT0" "$sb/sys/class/power_supply/AC"
echo Battery > "$sb/sys/class/power_supply/BAT0/type"
echo Mains > "$sb/sys/class/power_supply/AC/type"
echo 0 > "$sb/sys/class/power_supply/AC/online"
before_build=$(ls "$akernels" | sort)
sed -i 's/"9.10.4"/"9.10.5"/' "$work/releases.json"
rm -f "$astore/cache/tileWin/kernel/releases.json"
TILEWIN_KERNEL_RUNNING=$a3 R auto-run > "$work/out" 2>&1
check "on battery nothing is built" test "$(ls "$akernels" | sort)" = "$before_build"
check "  and the status says why" test "$(status power)" = battery
rm -rf "$sb/sys/class/power_supply"

# checksums without kernel.org's signature are not taken by the updates
mkdir -p "$work/gpg" && chmod 700 "$work/gpg"
GNUPGHOME=$work/gpg TILEWIN_KERNEL_OFFLINE=1 TILEWIN_KERNEL_REQUIRE_SIGNATURE=1 K build 9.9.4 device zstd off > "$work/out" 2>&1
check "a build of the updates needs kernel.org's signature" grep -q "signature" "$store/9.9.4-tilewin1/progress"
K delete 9.9.4-tilewin1 2>/dev/null

: > "$calls"
# a timer whose link was lost: switched on again at each run (Update now too)
# and at an installation (auto-timer)
for how in "auto-run" "auto-timer"; do
	touch "$work/timer-off"
	: > "$calls"
	TILEWIN_KERNEL_AUTO_MANUAL=1 R $how > "$work/out" 2>&1
	rm -f "$work/timer-off"
	check "$how switches a timer found off on again" grep -qx "systemctl enable tilewin-kernel-auto.timer" "$calls"
done

R auto-disable > "$work/out" 2>&1
check "auto-disable switches them off" grep -qx enabled=no "$sb/etc/tilewin/kernel-auto.conf"
check "  the timer too" grep -q "^systemctl disable --now tilewin-kernel-auto.timer" "$calls"
check "  and nothing is set for the next start" grep -qx 'bootctl set-oneshot ' "$calls"
R auto-run > "$work/out" 2>&1
check "  a run then does nothing" test "$(status state)" = off
unset TILEWIN_KERNEL_AUTO_INLINE TILEWIN_KERNEL_NOTIFY TILEWIN_KERNEL_DMESG

# ---------- the modules of the running kernel through an update ----------

keep_tool=$(dirname "$root_tool")/tilewin-keep-modules
if [ -f "$keep_tool" ]; then
	km=$work/keep/usr/lib/modules
	mkdir -p "$km/7.0.0-arch1/kernel/drivers" "$km/7.0.0-arch1/build" "$km/6.0.0-old"
	echo usb > "$km/7.0.0-arch1/kernel/drivers/usb.ko"
	echo kept > "$km/6.0.0-old/.tilewin-kept"
	KM() { TILEWIN_KEEP_MODULES_DIR=$km TILEWIN_KEEP_MODULES_RUNNING=7.0.0-arch1 bash "$keep_tool" "$@"; }
	KM pre
	check "keep-modules: before an update the running kernel's modules are linked aside" \
		test "$(stat -c %i "$km/7.0.0-arch1/kernel/drivers/usb.ko")" = "$(stat -c %i "$km/.tilewin-keep-7.0.0-arch1/kernel/drivers/usb.ko")"
	check "  without its headers" test ! -e "$km/.tilewin-keep-7.0.0-arch1/build"
	check "  and what was kept for a kernel that no longer runs goes" test ! -e "$km/6.0.0-old"
	rm -rf "$km/7.0.0-arch1/kernel" "$km/7.0.0-arch1/build" # the update takes them
	echo dep > "$km/7.0.0-arch1/modules.dep" # what depmod made stays behind
	KM post > "$work/out"
	check "  after it they are back" test -f "$km/7.0.0-arch1/kernel/drivers/usb.ko"
	check "  marked as kept" test -f "$km/7.0.0-arch1/.tilewin-kept"
	check "  and the aside copy is gone" test ! -e "$km/.tilewin-keep-7.0.0-arch1"
	KM pre
	KM post > "$work/out"
	check "  an update that leaves them is left alone" test ! -e "$km/.tilewin-keep-7.0.0-arch1" -a -f "$km/7.0.0-arch1/kernel/drivers/usb.ko"
	TILEWIN_KEEP_MODULES_DIR=$km TILEWIN_KEEP_MODULES_RUNNING=7.1.0-arch1 bash "$keep_tool" clean
	check "  once another kernel runs, they go" test ! -e "$km/7.0.0-arch1"
fi

if [ "$failures" -gt 0 ]; then
	echo "$failures check(s) failed"
	exit 1
fi
echo "all checks passed"
