#!/bin/bash
# Build XNU for redwood on Linux. Extra make args are passed through.
source "$(dirname "${BASH_SOURCE[0]}")/xnu-env.sh"
cd "$XNU_SRC" || exit 1
# The Wi-Fi driver's object (tools/mk-ath11k.sh or tools/mk-ath10k.sh) is linked into the kernel when it is there; make
# does not see it change, so the linked kernel is thrown away when it has.
if [ "${WIFI_ATH10K:-0}" = 1 ]; then
	LX=$XNUDEPS/build/ath10k/out/ath10k.o
elif [ -f "$XNUDEPS/build/ath11k/out/ath11k.o" ]; then
	LX=$XNUDEPS/build/ath11k/out/ath11k.o
else
	LX=$XNUDEPS/build/ath10k/out/ath10k.o
fi
STAMP=BUILD/obj/redwood-objects
if [ -f "$LX" ]; then now="$LX $(stat -c %Y "$LX")"; else LX= now=; fi
if [ -d BUILD/obj ] && [ "$(cat $STAMP 2>/dev/null)" != "$now" ]; then
	rm -f BUILD/obj/*/mach.*.unstripped
	echo "$now" > $STAMP
fi
# The iOS 27 line (xnu/lines/ios27, xnu-12377) builds from a fakeroot rather than an SDK and expects the Darwin
# sysctl values, the kernel version and the UBSAN decision spelled out -- the same set tools/vayu/build-mac.sh
# passes. Its UBSAN minimal runtime has no object to link on Linux, so the checks are off here. BCM2837 is not a
# machine config of that tree; CITRUS is this port's.
MAKE_IOS27=
if [ -f "$XNU_SRC/pexpert/pexpert/arm64/CITRUS.h" ]; then
	[ -d "$XNUDEPS/fakeroot-12377" ] || {
		echo "xnu-build: xnu-deps/fakeroot-12377 (firehose headers and library) is missing; see xnu/lines/ios27/files/PORTING.md" >&2
		exit 1
	}
	MACHINE=${MACHINE:-CITRUS}
	MAKE_IOS27="FAKEROOT_DIR=$XNUDEPS/fakeroot-12377 RC_DARWIN_KERNEL_VERSION=25.5.0 UBSAN_CHECKS= UBSAN_RUNTIME= TIGHTBEAMC=tightbeamc-not-supported"
	MAKE_IOS27="$MAKE_IOS27 MEMORY_SIZE=$(awk '/MemTotal/{printf "%d", $2*1024}' /proc/meminfo)"
	MAKE_IOS27="$MAKE_IOS27 SYSCTL_HW_PHYSICALCPU=$(nproc) SYSCTL_HW_LOGICALCPU=$(nproc) KERNEL_BUILDS_IN_PARALLEL=1"
fi
exec make REDWOOD_OBJECTS="$LX" SDKROOT=iphoneos ARCH_CONFIGS=ARM64 MACHINE_CONFIGS=${MACHINE:-BCM2837} KERNEL_CONFIGS=DEVELOPMENT \
  ARCH_STRING_FOR_CURRENT_MACHINE_CONFIG=arm64 BUILD_WERROR=0 BUILD_LTO=0 DO_CTFMERGE=0 \
  HOST_CC="clang -include $XNUDEPS/hostinc/hostcompat.h -I$XNUDEPS/hostinc -Wno-unused-command-line-argument -Wno-error=implicit-function-declaration" HOST_FLEX=flex HOST_BISON=bison HOST_GM4=m4 CC=xnu-clang CXX=xnu-clang++ LOGCOLORS=n $MAKE_IOS27 "$@"
