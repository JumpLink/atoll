#!/bin/sh
# device-fetch.sh OUT: the OnePlus 6T device zip's inputs, in OUT (new), as nura-to-vibeos's --kernel and --device-debs
# want them (the pins are fajita-pins.env's):
#   kernel/   the linux-fajita release's Image.gz-dtb, config, SOURCE and SHA256SUMS, its modules tar unpacked
#   debs/     the release's +fajita builds: libcamera0.7, libcamera-ipa, libcamera-v4l2, gstreamer1.0-libcamera and
#             ModemManager (modemmanager, libmm-glib0, gir1.2-modemmanager-1.0) and NetworkManager (network-manager, libnm0,
#             gir1.2-nm-1.0, network-manager-tui, network-manager-l10n). Where each is published:
#               kernel, modules, libcamera and ModemManager  only in the release of linux-fajita (its tars)
#               libcamera, NetworkManager  also as their own release of atoll-os/atoll (tags pkg/libcamera/*,
#                                          pkg/network-manager/*); the build there differs from the tar's (other bytes)
#               ModemManager               in no release of atoll-os/atoll, and not in VibeOS's archive at its newest
#                                          either; it comes from the kernel release's tar
#             The tars are the kernel release's own, so kernel and userspace builds belong together.
#   update-binary  LineageOS's updater (lineage-fetch.sh)
#   device-inputs.txt  every input with its sha256, for the release notes
# Every file is checked against the release's SHA256SUMS (the kernel's files) or SHA256SUMS-extra (the tars). Needs gh
# (a token in GH_TOKEN), curl, python3, tar, unzip and the network; no root.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
. "$here/fajita-pins.env"
OUT=${1:?usage: device-fetch.sh OUT}
[ ! -e "$OUT" ] || { echo "$OUT exists" >&2; exit 1; }
mkdir -p "$OUT/release" "$OUT/kernel" "$OUT/debs"
OUT=$(cd "$OUT" && pwd)

newest=$(gh release list -R "$FAJITA_KERNEL_REPO" --limit 1 --json tagName --jq '.[0].tagName' 2> /dev/null || true)
if [ -n "$newest" ] && [ "$newest" != "$FAJITA_KERNEL_RELEASE" ]; then
	echo "device-fetch: note: $FAJITA_KERNEL_REPO's newest release is $newest, pinned is $FAJITA_KERNEL_RELEASE (fajita-pins.env)"
fi
gh release download "$FAJITA_KERNEL_RELEASE" -R "$FAJITA_KERNEL_REPO" -D "$OUT/release" \
	-p 'Image.gz-dtb-*' -p 'config-*' -p 'modules-*.tar.gz' -p SOURCE -p SHA256SUMS -p SHA256SUMS-extra -p '*-debs-arm64.tar'
(
	cd "$OUT/release"
	# the kernel's files are in SHA256SUMS, the userspace tars in SHA256SUMS-extra
	cat SHA256SUMS SHA256SUMS-extra > ../sums
	sha256sum -c --quiet --ignore-missing ../sums
	for f in *; do
		case $f in SHA256SUMS | SHA256SUMS-extra) continue ;; esac
		awk -v n="$f" '$2 == n { f = 1 } END { exit !f }' ../sums ||
			{ echo "device-fetch: $f is not in the release's SHA256SUMS or SHA256SUMS-extra" >&2; exit 1; }
	done
	rm ../sums
)
mv "$OUT"/release/Image.gz-dtb-* "$OUT"/release/config-* "$OUT/release/SOURCE" "$OUT/release/SHA256SUMS" "$OUT/kernel/"
tar -xzf "$OUT"/release/modules-*.tar.gz -C "$OUT/kernel"
[ "$(ls -d "$OUT"/kernel/*/modules.dep | wc -l)" = 1 ] ||
	{ echo "device-fetch: the modules tar does not hold exactly one KERNELRELEASE/modules.dep" >&2; exit 1; }
for t in "$OUT"/release/*-debs-arm64.tar; do tar -xf "$t" -C "$OUT/debs"; done
n=$(ls "$OUT"/debs/*.deb | wc -l)
[ "$n" = 12 ] || { echo "device-fetch: $n packages in the tars, 12 expected (libcamera 4, ModemManager 3, NetworkManager 5)" >&2; exit 1; }
if ls "$OUT"/debs | grep -v '+fajita' | grep -q .; then echo "device-fetch: a package without +fajita in its version" >&2; exit 1; fi

sh "$here/lineage-fetch.sh" "$OUT" update-binary
{
	echo "kernel-release $FAJITA_KERNEL_RELEASE ($FAJITA_KERNEL_REPO)"
	sed 's/^/SOURCE: /' "$OUT/kernel/SOURCE"
	(cd "$OUT/release" && sha256sum -- *)
	(cd "$OUT/debs" && sha256sum -- *.deb)
	echo "nura-build $NURA_BUILD_URL"
	echo "cmdline-add $FAJITA_CMDLINE_ADD"
	sed 's/^/lineageos: /' "$OUT/lineage-inputs.txt"
} > "$OUT/device-inputs.txt"
rm -rf "$OUT/release"
echo "device-fetch: $OUT ($n device packages, kernel $FAJITA_KERNEL_RELEASE)"
