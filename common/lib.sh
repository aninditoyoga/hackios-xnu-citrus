# Shared by common/*.sh: find the workspace and load a device profile.
#   . "$(dirname "$(readlink -f "$0")")/lib.sh"; load_device "$1"
ROOT=$(cd "$(dirname "$(readlink -f "${BASH_SOURCE[0]}")")/.." && pwd)
cd "$ROOT" || exit 1

die() { echo "${0##*/}: $*" >&2; exit 1; }

# load_device <name>: common/devices/<name>.conf sets the variables documented in _template.conf
load_device() {
	local name=${1:-${DEVICE:-}}
	[ -n "$name" ] || die "which device? $(ls common/devices | sed -n 's/\.conf$//p' | grep -v '^_' | tr '\n' ' ')"
	local conf=common/devices/$name.conf
	[ -f "$conf" ] || die "no profile $conf (common/new-device.sh $name makes one)"
	# shellcheck disable=SC1090
	. "$conf"
	DEVICE=$name
	export DEVICE KIND
	echo "${0##*/}: device $DEVICE -- $NAME ($KIND)"
}

have_userland() {
	[ -d .userland.git ] || [ -f userland/build.sh ] || die "the userland is not here: run common/setup.sh"
}

resolve_ios_version() {
	local v=${IOS_VERSION:-auto}
	if [ "$v" = auto ]; then
		if [ -f xnu-src/ios27/BUILD/obj/mach.development.citrus ]; then
			v=27
		else
			v=16
		fi
	fi
	case "$v" in
	16|27) IOS_VERSION=$v; export IOS_VERSION ;;
	*) die "unknown IOS_VERSION=$v (expected auto, 16, or 27)" ;;
	esac
}

resolve_kernel_path() {
	resolve_ios_version
	if [ "$IOS_VERSION" = 27 ]; then
		local k=xnu-src/ios27/BUILD/obj/mach.development.citrus
		[ -f "$k" ] || die "missing iOS 27 kernel ($k)"
		echo "$k"
	else
		local k=xnu-src/xnu-8796.121.2/BUILD/obj/DEVELOPMENT_ARM64_BCM2837/mach.development.bcm2837
		[ -f "$k" ] || k=prebuilt/mach.development.bcm2837
		[ -f "$k" ] || die "missing iOS 16 kernel ($k)"
		echo "$k"
	fi
}

resolve_loader_path() {
	local l=xnuloader/loader.efi
	[ -f "$l" ] || l=prebuilt/loader.efi
	[ -f "$l" ] || die "missing loader ($l)"
	echo "$l"
}

resolve_root_image() {
	resolve_ios_version
	if [ -n "${ROOT_IMAGE:-}" ]; then
		echo "$ROOT_IMAGE"
		return 0
	fi
	if [ "$IOS_VERSION" = 27 ]; then
		if [ -f out/root-full.img ]; then echo "out/root-full.img"
		elif [ -f out/citrus-rootfs-ios27.hfs ]; then echo "out/citrus-rootfs-ios27.hfs"
		fi
	else
		if [ -f userland/system.apfs ]; then echo "userland/system.apfs"
		elif [ -f userland/root.apfs ]; then echo "userland/root.apfs"
		fi
	fi
}

ensure_opencore() {
	OPENCORE_DIR=${OPENCORE_DIR:-xnu-opencore}
	if [ ! -x "$OPENCORE_DIR/opencore" ] && [ ! -f "$OPENCORE_DIR/opencore" ]; then
		command -v git >/dev/null || die "git is required to clone xnu-opencore into $OPENCORE_DIR"
		echo "opencore: cloning https://github.com/oosexgang/xnu-opencore.git into $OPENCORE_DIR"
		git clone --depth 1 https://github.com/oosexgang/xnu-opencore.git "$OPENCORE_DIR" ||
			die "failed to clone xnu-opencore"
	fi
	OPENCORE_OUT=${OPENCORE_OUT:-$OPENCORE_DIR/out/$DEVICE}
	OPENCORE_DUMP=${OPENCORE_DUMP:-$OPENCORE_OUT/dump}
	OPENCORE_EFI=${OPENCORE_EFI:-$OPENCORE_OUT/EFI}
	export OPENCORE_DIR OPENCORE_OUT OPENCORE_DUMP OPENCORE_EFI
}
