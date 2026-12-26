#!/bin/bash
# One Unreal Engine 4 APK as an iOS app that opens straight into the game, with no JIT.
#
#   scripts/build_direct_ipa.sh <game.apk> <name> [out.ipa]
#
# HUSK_PROXY=<host:port> builds in a proxy for the game's HTTP, used where the system has none set.
# The game's libraries are converted to dylibs here (husk-tl-aot.c) and embedded as the app's own, so whatever signs the app
# (AltStore, SideStore, Xcode) signs the game's code with it. The IPA contains the game: keep it to yourself.
# Needs build/ios-arm64/sysroot/lib/libANGLE-shared.dylib (scripts/build_angle_ios.sh).
set -euo pipefail
R="$(cd "$(dirname "$0")/.." && pwd)"
[ $# -ge 2 ] || { sed -n 4p "$0"; exit 2; }
APK="$1"; NAME="$2"; OUT="${3:-$R/build/$NAME.ipa}"
ANGLE="$R/build/ios-arm64/sysroot/lib/libANGLE-shared.dylib"
[ -f "$APK" ] || { echo "no APK at $APK" >&2; exit 1; }
[ -f "$ANGLE" ] || { echo "ANGLE is missing: run scripts/build_angle_ios.sh" >&2; exit 1; }

W="$R/build/direct"; O="$W/obj"; APP="$W/Payload/Game.app"
rm -rf "$W"; mkdir -p "$O" "$APP/Frameworks" "$W/apk"
N="$R/src/translation-layer-next"; T="$R/src/translation-layer"

echo "==> compiling"
printf '%s\0' "$R/src/direct/main.m" "$N"/*.c "$N"/*.m "$T"/*.c |
    O="$O" N="$N" T="$T" xargs -0 -P "$(sysctl -n hw.ncpu)" -n 1 sh -c \
    'xcrun --sdk iphoneos clang -target arm64-apple-ios15.5 -O2 -fobjc-arc -w -I"$T" -I"$N" -c "$0" -o "$O/$(basename "$0").o"'
FW=(); for f in AVFoundation Accelerate AudioToolbox AuthenticationServices CFNetwork CoreFoundation CoreGraphics CoreMedia CoreMotion CoreText CoreVideo Foundation GameController IOSurface \
    ImageIO Metal QuartzCore Security UIKit VideoToolbox WebKit; do FW+=(-framework "$f"); done
xcrun --sdk iphoneos clang -target arm64-apple-ios15.5 "$O"/*.o -lz -lresolv -lsqlite3 "${FW[@]}" \
    -Wl,-rpath,@executable_path/Frameworks -o "$APP/Game"

echo "==> converting the game's libraries"
bash "$R/tools/regress/build.sh" tools/elf2macho-test.c "$W/elf2macho" -w
unzip -qo "$APK" 'lib/arm64-v8a/*.so' -d "$W/apk"
unzip -qo "$APK" 'res/drawable-xxxhdpi*/icon.png' -d "$W/apk" || echo "no icon found in the APK: the app will have a blank one"
for so in "$W"/apk/lib/arm64-v8a/*.so; do "$W/elf2macho" "$so" "$APP/Frameworks/" --ios; done

echo "==> bundling"
cp "$ANGLE" "$APP/Frameworks/"
cp "$APK" "$APP/game.apk"
cp "$R/src/app/Husk/Resources/cacert.pem" "$APP/"
cp "$R/src/direct/Info.plist" "$APP/Info.plist"
plutil -replace CFBundleDisplayName -string "$NAME" "$APP/Info.plist"
if [ -n "${HUSK_PROXY:-}" ]; then
    plutil -replace HuskProxy -string "$HUSK_PROXY" "$APP/Info.plist"
    plutil -replace NSAppTransportSecurity -json '{"NSAllowsArbitraryLoads":true}' "$APP/Info.plist"     # or iOS refuses the proxy's own certificate
fi
for icon in "$W"/apk/res/drawable-xxxhdpi*/icon.png; do
    [ -f "$icon" ] || continue
    for s in 2 3; do sips -z $((60 * s)) $((60 * s)) "$icon" --out "$APP/Icon60@${s}x.png" >/dev/null; done
done

# ad hoc, inside out; the installer signs it again with a real certificate
for f in "$APP"/Frameworks/*.dylib; do codesign --force --sign - --timestamp=none "$f"; done
codesign --force --sign - --timestamp=none --entitlements "$R/src/direct/Game.entitlements" "$APP"
codesign --verify --deep --strict "$APP"
mkdir -p "$(dirname "$OUT")"; rm -f "$W/out.ipa"
(cd "$W" && zip -qry -6 out.ipa Payload)
mv -f "$W/out.ipa" "$OUT"
echo "==> $OUT ($(du -h "$OUT" | cut -f1))"
