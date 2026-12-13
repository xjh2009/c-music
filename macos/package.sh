#!/usr/bin/env bash
set -euo pipefail

if [[ $# -ne 3 ]]; then
    echo "Usage: $0 <macOS executable> <version> <output.dmg>" >&2
    exit 2
fi

binary=$1
version=$2
output=$3
if [[ ! $version =~ ^[0-9]+\.[0-9]+\.[0-9]+$ || $output != *.dmg ]]; then
    echo "Expected a three-part version and a .dmg output path" >&2
    exit 2
fi

minimum=$(vtool -show-build "$binary" | awk '$1 == "minos" || $1 == "version" { print $2; exit }')
if [[ -z $minimum ]]; then
    echo "Cannot determine the minimum macOS version of $binary" >&2
    exit 1
fi

repo=$(cd "$(dirname "$0")/.." && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/b-music-dmg.XXXXXX")
mounted=false
cleanup() {
    if "$mounted"; then
        hdiutil detach "$work/mount" >/dev/null || return
    fi
    rm -rf "$work"
}
trap cleanup EXIT

app="$work/image/B Music.app"
contents="$app/Contents"
iconset="$work/AppIcon.iconset"
mkdir -p "$contents/MacOS" "$contents/Resources" "$iconset" "$work/mount"
install -m 755 "$binary" "$contents/MacOS/b-music"

python3 - "$contents/Info.plist" "$version" "$minimum" "$repo/assets/app.ico" "$work/icon.png" <<'PY'
import plistlib
import struct
import sys
from pathlib import Path

plist, version, minimum, icon, png = sys.argv[1:]
with Path(plist).open("wb") as file:
    plistlib.dump({
        "CFBundleDisplayName": "B Music",
        "CFBundleExecutable": "b-music",
        "CFBundleIconFile": "AppIcon.icns",
        "CFBundleIdentifier": "io.github.xjh2009.cmusic",
        "CFBundleInfoDictionaryVersion": "6.0",
        "CFBundleName": "B Music",
        "CFBundlePackageType": "APPL",
        "CFBundleShortVersionString": version,
        "CFBundleVersion": version,
        "LSApplicationCategoryType": "public.app-category.music",
        "LSMinimumSystemVersion": minimum,
        "NSHighResolutionCapable": True,
    }, file)

data = Path(icon).read_bytes()
_, _, count = struct.unpack_from("<HHH", data)
for entry in range(count):
    width, height, _, _, _, _, length, offset = struct.unpack_from("<BBBBHHII", data, 6 + entry * 16)
    image = data[offset:offset + length]
    if width == height == 0 and image.startswith(b"\x89PNG\r\n\x1a\n"):
        Path(png).write_bytes(image)
        break
else:
    raise SystemExit("Missing 256 px PNG in assets/app.ico")
PY

for size in 16 32 128 256 512; do
    name="icon_${size}x${size}"
    retina=$((size * 2))
    sips -z "$size" "$size" "$work/icon.png" --out "$iconset/$name.png" >/dev/null
    sips -z "$retina" "$retina" "$work/icon.png" --out "$iconset/$name@2x.png" >/dev/null
done
iconutil -c icns -o "$contents/Resources/AppIcon.icns" "$iconset"
plutil -lint "$contents/Info.plist"
codesign --force --sign - "$app"

ln -s /Applications "$work/image/Applications"
hdiutil create -volname "B Music" -srcfolder "$work/image" -format UDZO "$work/B Music.dmg"
hdiutil verify "$work/B Music.dmg"
hdiutil attach -readonly -nobrowse -mountpoint "$work/mount" "$work/B Music.dmg" >/dev/null
mounted=true
codesign --verify --strict "$work/mount/B Music.app"
test -x "$work/mount/B Music.app/Contents/MacOS/b-music"
test "$(readlink "$work/mount/Applications")" = /Applications
hdiutil detach "$work/mount" >/dev/null
mounted=false

mkdir -p "$(dirname "$output")"
mv -f "$work/B Music.dmg" "$output"
