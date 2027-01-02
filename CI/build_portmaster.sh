#!/usr/bin/env bash

set -euo pipefail

build_dir="out/build/portmaster-release"
package_root="out/portmaster"
package_dir="$package_root/vcmi"

rm -rf "$build_dir" "$package_root"

cmake --preset portmaster-release
cmake --build --preset portmaster-release --parallel "$(nproc)"

mkdir -p "$package_dir/bin" "$package_dir/libs"

for executable in vcmiclient vcmiserver; do
	install -m 755 "$build_dir/bin/$executable" "$package_dir/bin/$executable"
done

install -m 755 vcmibuilder "$package_dir/bin/vcmibuilder"
for executable in innoextract unshield; do
	install -m 755 "$(command -v "$executable")" "$package_dir/bin/$executable"
done

find "$build_dir/bin" -maxdepth 1 -type f -name '*.so*' -exec cp -L '{}' "$package_dir/libs/" \;

# Bundle non-system libraries that are not guaranteed to be present in PortMaster firmware.
license_packages=(innoextract unshield)
while IFS= read -r dependency; do
	cp -L "$dependency" "$package_dir/libs/$(basename "$dependency")"
	case "$dependency" in
		/opt/vcmi-ffmpeg/*|/usr/local/lib/libboost_*|/usr/local/lib/libtbb*)
			# Licenses for dependencies built from source are preserved by the container.
			;;
		*)
			package=$(dpkg-query --search "$dependency" 2>/dev/null | head -n 1 | cut -d: -f1 || true)
			if [[ -z "$package" ]]; then
				package=$(dpkg-query --search "*/$(basename "$dependency")" 2>/dev/null \
					| head -n 1 | cut -d: -f1 || true)
			fi
			if [[ -z "$package" ]]; then
				echo "Could not identify license owner for bundled dependency: $dependency" >&2
				exit 1
			fi
			license_packages+=("$package")
			;;
	esac
done < <(
	find "$package_dir/bin" "$package_dir/libs" -type f -print0 \
		| xargs -0 -r ldd 2>/dev/null \
		| awk '/=> \// { print $3 } /^\// { print $1 }' \
		| grep -E '/(libav|libboost_|libbz2|libcrypto|libicu|libluajit|liblzma|libminizip|libsquish|libsw|libtbb|libunshield)[^/]*\.so|/libz\.so' \
		| sort -u
)

unshield_library="$(readelf -d "$package_dir/bin/unshield" | sed -n 's/.*Shared library: \[\(libunshield\.so[^]]*\)\]/\1/p')"
if [[ -n "$unshield_library" && ! -f "$package_dir/libs/$unshield_library" ]]; then
	echo "Missing unshield runtime library: $unshield_library" >&2
	exit 1
fi

cp -a Mods config "$package_dir/"
cp license.txt "$package_dir/"
mkdir -p "$package_dir/licenses"
install -m 644 license.txt "$package_dir/licenses/LICENSE.VCMI.txt"
install -m 644 /opt/vcmi-licenses/LICENSE.*.txt "$package_dir/licenses/"
printf '%s\n' "${license_packages[@]}" | sort -u | while IFS= read -r package; do
	copyright="/usr/share/doc/$package/copyright"
	if [[ ! -f "$copyright" ]]; then
		echo "Missing license information for bundled package: $package" >&2
		exit 1
	fi
	install -m 644 "$copyright" "$package_dir/licenses/LICENSE.$package.txt"
done
install -m 755 portmaster/VCMI.sh "$package_root/VCMI.sh"
install -m 644 portmaster/port.json portmaster/gameinfo.xml portmaster/README.md \
	portmaster/cover.png portmaster/screenshot.jpg "$package_root/"
install -m 644 portmaster/README.md "$package_dir/vcmi.md"
install -m 644 portmaster/cover.png "$package_dir/"
install -m 644 portmaster/settings.json "$package_dir/default-settings.json"

{
	printf 'commit=%s\n' "${VCMI_BUILD_COMMIT:-unknown}"
	printf 'built=%s\n' "$(date -u +%Y-%m-%dT%H:%M:%SZ)"
} > "$package_dir/build-info.txt"

# Hardware acceleration libraries are unavailable on framebuffer-only firmware.
if find "$package_dir/libs" -maxdepth 1 -type f \
	\( -name 'libav*.so*' -o -name 'libsw*.so*' \) \
	-exec readelf -d '{}' \; \
	| grep -Eq 'Shared library: \[lib(va|va-drm|drm|vdpau|X11)\.so'; then
	echo 'FFmpeg unexpectedly depends on a host graphics stack.' >&2
	exit 1
fi

find "$package_dir/bin" "$package_dir/libs" -type f -exec file '{}' \;
if find "$package_dir/bin" "$package_dir/libs" -type f -exec ldd '{}' \; 2>&1 | grep -F 'not found'; then
	echo 'One or more runtime libraries are missing from the build environment.' >&2
	exit 1
fi
