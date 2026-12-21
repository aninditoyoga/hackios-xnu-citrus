#!/bin/bash
# Build everything a device needs, in order, skipping what cannot be built on this machine.
#
# usage: common/build.sh <device> [userland/build.sh variables...]
#   common/build.sh qemu-virt
#   common/build.sh redwood GL=1
#
#   1. kernel   xnu/apply.sh, xnu-deps/setup.sh, xnu-build.sh   -- only with theos + iPhoneOS16.5.sdk,
#                                                                  otherwise prebuilt/ is used
#   2. loader   xnuloader/build.sh                              -- only with clang + lld-link
#   3. images   userland/build.sh (REST=1 and the profile's USERLAND_VARS)
#                                                               -- needs ios165/fetch.sh to have run
#   4. boot     mkxnuimg.py -> out/<device>-boot.img             -- phones: the UEFI image for `fastboot boot`
#
#   SKIP="kernel loader images boot"   leave steps out
. "$(dirname "$(readlink -f "$0")")/lib.sh"
load_device "$1"; shift
skip() { [[ " $SKIP " == *" $1 "* ]]; }
BOOTLOADER=${BOOTLOADER:-silicium}
resolve_ios_version
mkdir -p out

if ! skip kernel; then
	if [ "$IOS_VERSION" = 27 ]; then
		K=xnu-src/ios27/BUILD/obj/mach.development.citrus
		if [ -f "$K" ]; then
			echo "build: iOS 27 kernel $(stat -c %s "$K") bytes ($K)"
		else
			echo "build: iOS 27 kernel not built yet; build it with xnu/line.sh apply ios27 && ./xnu-build.sh"
		fi
	elif [ -d "${THEOS:-$HOME/theos}/sdks/iPhoneOS16.5.sdk" ] && command -v clang >/dev/null; then
		[ -d xnu-src ] || xnu/apply.sh
		[ -x xnu-deps/host/bin/ld64 ] || xnu-deps/setup.sh
		# Wi-Fi radio driver: ath11k (WCN6750) or ath10k (WCN3980)
		[ "$WIFI_ATH11K" = 1 ] && [ ! -f xnu-deps/build/ath11k/out/ath11k.o ] && { tools/mk-ath11k.sh && tools/mk-wlfw.sh; }
		[ "$WIFI_ATH10K" = 1 ] && [ ! -f xnu-deps/build/ath10k/out/ath10k.o ] && tools/mk-ath10k.sh
		# the export check fails after the kernel is linked, on purpose (xnu/README.md): judge by the file
		touch out/.kernel-start
		WIFI_ATH10K=${WIFI_ATH10K:-0} ./xnu-build.sh -j"$(nproc)" -k > out/kernel-build.log 2>&1 || true
		K=xnu-src/xnu-8796.121.2/BUILD/obj/DEVELOPMENT_ARM64_BCM2837/mach.development.bcm2837
		[ -f $K ] && { [ $K -nt out/.kernel-start ] || ! grep -q "error:" out/kernel-build.log; } &&
			echo "build: kernel $(stat -c %s $K) bytes" || die "kernel build failed, see out/kernel-build.log"
	else
		echo "build: no theos/iPhoneOS16.5.sdk: using prebuilt/mach.development.bcm2837"
	fi
fi

if ! skip loader; then
	if command -v clang >/dev/null && command -v lld-link >/dev/null; then
		xnuloader/build.sh "$DEVICE" && echo "build: loader xnuloader/loader.efi"
	else
		echo "build: no clang/lld-link: using prebuilt/loader.efi"
	fi
fi

if ! skip images; then
	if [ "$IOS_VERSION" = 27 ] && [ "${FORCE_USERLAND:-0}" != 1 ]; then
		R=$(resolve_root_image || true)
		[ -n "$R" ] && echo "build: iOS 27 root image $R" || echo "build: no iOS 27 root image yet (out/citrus-rootfs-ios27.hfs or out/root-full.img)"
	else
		have_userland
		[ -d ios165/rootfs ] || die "no iOS files yet: run ios165/fetch.sh first (it downloads them from Apple to this machine)"
		env REST=1 $USERLAND_VARS "$@" userland/build.sh
	fi
fi

if ! skip boot && [ "$KIND" = phone ]; then
	if [ "$BOOTLOADER" = opencore ]; then
		ensure_opencore
		K=$(resolve_kernel_path)
		L=$(resolve_loader_path)
		R=$(resolve_root_image || true)
		if [ ! -d "$OPENCORE_DUMP" ]; then
			echo "build: dumping phone via xnu-opencore into $OPENCORE_DUMP"
			"$OPENCORE_DIR/opencore" dump ${OPENCORE_ROOT:+--root} -o "$OPENCORE_DUMP" ||
				die "opencore dump failed (connect phone via ADB or set OPENCORE_DUMP)"
		fi
		oc_args=(-o "$OPENCORE_OUT" --kernel "$K" --loader "$L")
		[ -n "${DTB:-}" ] && [ -f "$DTB" ] && oc_args+=(--dtb "$DTB")
		[ -n "$R" ] && [ -f "$R" ] && oc_args+=(--root-image "$R")
		for arg in ${BOOTARGS:-}; do
			oc_args+=(--arg "$arg")
		done
		"$OPENCORE_DIR/opencore" build "$OPENCORE_DUMP" "${oc_args[@]}"
		"$OPENCORE_DIR/opencore" pack "$OPENCORE_EFI" -o "out/$DEVICE-boot.img"
		echo "build: out/$DEVICE-boot.img (OpenCore iOS $IOS_VERSION) -- boot it with: BOOTLOADER=opencore IOS_VERSION=$IOS_VERSION common/run.sh $DEVICE"
	else
		# the UEFI with the loader inside, the way `xl enter` makes it: the loader then brings up its USB link
		L=$(resolve_loader_path)
		python3 xnuloader/mkpayload.py -o out/usb-payload.bin loader.efi="$L" --usb > /dev/null
		FD_BASE=$FD_BASE FD_SIZE=$FD_SIZE PAYLOAD_BASE=$PAYLOAD_BASE UEFI_FD=$UEFI_FD DTB=$DTB UEFI_TARGET=$UEFI_TARGET \
			python3 mkxnuimg.py -p out/usb-payload.bin -o "out/$DEVICE-boot.img"
		echo "build: out/$DEVICE-boot.img -- boot it with: fastboot boot out/$DEVICE-boot.img (or common/run.sh $DEVICE)"
	fi
fi
