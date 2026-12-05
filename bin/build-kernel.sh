#!/usr/bin/env bash
# Build the Cosmo kernel: pinned upstream base + file-tree delta + Cosmo-only
# defconfig (kernel/config/cosmo_defconfig) + config fragment (cosmo.config).
#
#   bin/build-kernel.sh            # fetch base if needed, overlay delta, build
#   bin/build-kernel.sh dtbs       # just the DTB (quick check)
#
# Output: out/Image.gz, out/mt6771-cosmo-communicator.dtb, out/Image.gz-dtb,
# out/modroot/lib/modules/<release> (stripped modules)
# (Image.gz with the DTB appended, as the stock 4.4 build produces it for LK).
# Boot-image packing is NOT done here yet: the LK boot contract is open (P0).
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
source "$ROOT/kernel/BASE"

SRC="$ROOT/build/src"
OBJ="$ROOT/build/obj"
OUT="$ROOT/out"
# COSMO_DTB picks the board DTB: mt6771-cosmo-communicator (NT36672 panel,
# default) or mt6771-cosmo-communicator-ssd2092 (SSD2092 panel). A "-md1"
# suffix (and mt6771-cosmo-communicator-ssd2092-stockdtbo-md1) is the same
# board with the experimental modem node enabled (modem/README.md).
COSMO_DTB="${COSMO_DTB:-mt6771-cosmo-communicator}"
DTB="mediatek/$COSMO_DTB.dtb"
# Native gcc on an arm64 host (hydra); cross gcc elsewhere. Override with
# CROSS_COMPILE=... if needed.
if [[ "$(uname -m)" == aarch64 ]]; then
	CROSS_COMPILE="${CROSS_COMPILE-}"
else
	CROSS_COMPILE="${CROSS_COMPILE-aarch64-linux-gnu-}"
fi
JOBS="${JOBS:-$(nproc)}"
# LOCALVERSION= (set but empty) stops setlocalversion adding "-dirty": the
# delta always leaves the base tree modified. The release is
# <version>-cosmo (CONFIG_LOCALVERSION in cosmo.config) plus KLOCAL, if set.
# KLOCAL=-k1 gives a test kernel its own /lib/modules/<release> on the
# device, so the previous kernel and its modules stay a working way back.
# Commit the kernel is built from, taken now (the checkout may move during
# the build). Saved next to the modules: gemini-debian's image build reads it
# for /etc/gemini/build-info instead of asking git at image time.
KREV="$(git -C "$ROOT" rev-parse --short HEAD)"
[[ -z "$(git -C "$ROOT" status --porcelain --untracked-files=no)" ]] || KREV="$KREV +uncommitted changes"
MK=(make -C "$SRC" O="$OBJ" ARCH=arm64 CROSS_COMPILE="$CROSS_COMPILE" LOCALVERSION="${KLOCAL-}" -j"$JOBS")

fetch_base() {
	if [[ ! -d "$SRC/.git" ]]; then
		mkdir -p "$(dirname "$SRC")"
		git clone --depth 1 --branch "$BASE_TAG" "$BASE_URL" "$SRC"
	fi
	local head
	head="$(git -C "$SRC" rev-parse HEAD)"
	if [[ "$head" != "$BASE_COMMIT" ]]; then
		echo "base mismatch: $SRC is $head, kernel/BASE pins $BASE_COMMIT" >&2
		exit 1
	fi
	# Reset to pristine base so deleted delta files never linger.
	git -C "$SRC" reset -q --hard "$BASE_COMMIT"
	git -C "$SRC" clean -qfdx
}

apply_delta() {
	cp -a "$ROOT/kernel/delta/." "$SRC/"
	echo "delta applied: $(git -C "$SRC" status --short | wc -l) files differ from $BASE_TAG"
}

configure() {
	mkdir -p "$OBJ"
	# Cosmo-only base config (MT6771 platform, board drivers, plug-in USB
	# classes, filesystems). Edit it with: make savedefconfig, then copy
	# build/obj/defconfig back. Documented choices stay in cosmo.config.
	cp "$ROOT/kernel/config/cosmo_defconfig" "$OBJ/.config"
	"${MK[@]}" olddefconfig
	"$SRC/scripts/kconfig/merge_config.sh" -m -O "$OBJ" \
		"$OBJ/.config" "$ROOT/kernel/config/cosmo.config"
	"${MK[@]}" olddefconfig
	# Fail loudly if the fragment asked for something Kconfig dropped.
	local missing=0
	while IFS= read -r line; do
		[[ "$line" =~ ^(#\ )?CONFIG_ ]] || continue
		grep -qxF "$line" "$OBJ/.config" || { echo "not applied: $line" >&2; missing=1; }
	done < <(sed 's/=n$/ is not set/; s/^\(CONFIG_[A-Z0-9_]*\) is not set$/# \1 is not set/' \
		"$ROOT/kernel/config/cosmo.config")
	return $missing
}

fetch_base
apply_delta
configure

mkdir -p "$OUT"
if [[ "${1:-}" == "dtbs" ]]; then
	"${MK[@]}" W=1 "$DTB"
	cp "$OBJ/arch/arm64/boot/dts/$DTB" "$OUT/"
	exit 0
fi

"${MK[@]}" Image.gz "$DTB" modules
cp "$OBJ/arch/arm64/boot/Image.gz" "$OUT/"
cp "$OBJ/arch/arm64/boot/dts/$DTB" "$OUT/"
cat "$OUT/Image.gz" "$OUT/$(basename "$DTB")" > "$OUT/Image.gz-dtb"
# Which DTB is appended: bin/build-boot-img.sh checks that one (rule 5).
echo "$COSMO_DTB" > "$OUT/Image.gz-dtb.dtbname"
# Modules for the root filesystem (gemini-debian DEVICE=cosmo picks them up
# from out/modroot/lib/modules/<release>).
rm -rf "$OUT/modroot"
"${MK[@]}" INSTALL_MOD_PATH="$OUT/modroot" INSTALL_MOD_STRIP=1 modules_install >/dev/null
rm -f "$OUT"/modroot/lib/modules/*/build "$OUT"/modroot/lib/modules/*/source
echo "$KREV" > "$OUT/modroot/cosmo-linux618-rev"
echo "modules: $(du -sh "$OUT/modroot" | cut -f1) in out/modroot"
echo "built $(cat "$OBJ/include/config/kernel.release")"
sha256sum "$OUT/Image.gz-dtb"
