#!/bin/bash
# The Linux AppImage: the release's inhale-builder (packaging/release.sh linux), with its own windows, which carries the
# sources and every build tool, so a player needs no compiler and nothing is downloaded. No game data and nothing made
# from it is in it. AppRun copies inhale-builder out into a version folder before it runs it.
#
#   packaging/linux/deps.sh            (the packer: packaging/linux/docker.sh runs all three)
#   packaging/release.sh linux         -> work/pkg/dist/inhale-builder-<version>-linux-x64
#   packaging/linux/appimage.sh        -> work/pkg/dist/Inhale-x86_64.AppImage
#   (on ARM64: release.sh linux-arm64, and Inhale-aarch64.AppImage)
set -euo pipefail
cd "$(dirname "$0")/../.."
ROOT=$PWD
B=$ROOT/work/pkg
DEPS=${DEPS:-$B/linux-deps}
APPDIR=$B/AppDir
VERSION=${INHALE_VERSION:-$(git describe --tags --long --always --match "v[0-9]*" 2>/dev/null || echo dev)}
# (inhale: for the system it runs on)
case "$(uname -m)" in
    aarch64) SYSTEM=linux-arm64 PLATFORM=linux-arm64 MACHINE=aarch64 ;;
    *) SYSTEM=linux PLATFORM=linux-x64 MACHINE=x86_64 ;;
esac
FULL=$B/dist/inhale-builder-$VERSION-$PLATFORM
[ -f "$FULL" ] || { echo "appimage.sh: no $FULL (packaging/release.sh $SYSTEM makes it)" >&2; exit 1; }

rm -rf "$APPDIR"
L=$APPDIR/usr/lib/inhale
T=$APPDIR/usr/share/inhale
mkdir -p "$L" "$T"
cp "$FULL" "$L/Inhale"
chmod 755 "$L/Inhale"
printf '%s\n' "$VERSION" > "$L/VERSION"   # (AppRun copies the program again when this changes)
cp -a packaging/licenses "$T/licenses"
cp LICENSE CREDITS.md README.md PROVENANCE.md "$T/"
find "$T" -name __pycache__ -prune -exec rm -rf {} +

# ---- the AppDir's own files ----
cp packaging/linux/AppRun "$APPDIR/AppRun" && chmod 755 "$APPDIR/AppRun"
cp packaging/linux/inhale-builder.desktop "$APPDIR/"
cp assets/inhale.png "$APPDIR/inhale-builder.png"
mkdir -p "$APPDIR/usr/share/icons/hicolor/512x512/apps"
cp assets/inhale.png "$APPDIR/usr/share/icons/hicolor/512x512/apps/inhale-builder.png"

OUT=$B/dist/Inhale-$MACHINE.AppImage
rm -f "$OUT"
ARCH=$MACHINE APPIMAGE_EXTRACT_AND_RUN=1 "$DEPS/appimagetool" --runtime-file "$DEPS/runtime-$MACHINE" --comp zstd "$APPDIR" "$OUT"
echo "$OUT ($VERSION): $(du -h "$OUT" | cut -f1)"
