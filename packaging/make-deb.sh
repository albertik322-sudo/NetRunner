#!/usr/bin/env bash
# No root needed. Package a native build against the current distribution.
set -euo pipefail
cd "$(dirname "$0")/.."
build="${BUILD_DIR:-out/linux-release}"
out="${DIST_DIR:-dist}"
if [[ ${1:-} != --skip-build ]]; then BUILD_DIR="$build" BUILD_TESTING=OFF bash build.sh; fi
version="$(sed -n 's/^CMAKE_PROJECT_VERSION:STATIC=//p' "$build/CMakeCache.txt")"
[ -n "$version" ] && [ -x "$build/nettracer" ] || { echo 'Сначала соберите приложение.' >&2; exit 1; }
mkdir -p "$out" "$build/pkg"
tmp="$(mktemp -d "$build/pkg/nettracer.XXXXXXXX")"
trap 'rm -rf -- "$tmp"' EXIT
root="$(realpath "$tmp")/root"
DESTDIR="$root" cmake --install "$build" --prefix /usr --strip
desktop-file-validate "$root/usr/share/applications/nettracer.desktop"
mkdir -p "$root/DEBIAN" "$tmp/debian"
printf 'Source: nettracer\n\nPackage: nettracer\nArchitecture: any\n' >"$tmp/debian/control"
arch="$(dpkg --print-architecture)"
deps="$(cd "$tmp" && dpkg-shlibdeps -O -e"$root/usr/bin/nettracer" | sed -n 's/^shlibs:Depends=//p')"
[ -n "$deps" ] || exit 1
cat >"$root/DEBIAN/control" <<EOF
Package: nettracer
Version: $version
Section: education
Priority: optional
Architecture: $arch
Maintainer: NetRunner project <nettracer@localhost>
Installed-Size: $(du -sk "$root/usr"|cut -f1)
Depends: $deps, qt6-qpa-plugins (>= 6.8), qml6-module-qtquick, qml6-module-qtquick-window, qml6-module-qtquick-layouts, qml6-module-qtquick-controls, qml6-module-qtquick-templates, qml6-module-qtquick-dialogs, qml6-module-qtqml, qml6-module-qtqml-workerscript, qml6-module-qtqml-models, qml6-module-qtcore, shared-mime-info
Recommends: qt6-wayland, qt6-translations-l10n
Description: NetRunner network simulator with interactive labs in Russian
 Explore Ethernet, Wi-Fi, routing, services and packet captures in an
 isolated simulation. Includes training assignments and topology examples.
EOF
(cd "$root" && find usr -type f -print0 | sort -z | xargs -0 md5sum >DEBIAN/md5sums)
target="$out/nettracer_${version}_${arch}.deb"
dpkg-deb --root-owner-group --build "$root" "$target"
dpkg-deb --info "$target"
