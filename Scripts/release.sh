#!/bin/bash
# Builds, signs (Developer ID, hardened runtime), notarizes and staples a release zip.
#
#   API_KEY_ID=... API_ISSUER_ID=... Scripts/release.sh
#
# Needs a "Developer ID Application" identity in the keychain and an App Store
# Connect API key at ~/.appstoreconnect/private_keys/AuthKey_<API_KEY_ID>.p8.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

: "${API_KEY_ID:?set API_KEY_ID}"
: "${API_ISSUER_ID:?set API_ISSUER_ID}"
API_KEY_FILE="$HOME/.appstoreconnect/private_keys/AuthKey_${API_KEY_ID}.p8"
[[ -f "$API_KEY_FILE" ]] || { echo "ERROR: missing $API_KEY_FILE" >&2; exit 1; }

IDENTITY=$(security find-identity -v -p codesigning | grep "Developer ID Application" | head -1 | sed 's/.*"\(.*\)"/\1/')
[[ -n "$IDENTITY" ]] || { echo "ERROR: no 'Developer ID Application' identity in the keychain." >&2; exit 1; }

VERSION=$(sed -nE 's/^project\(Contour VERSION ([0-9.]+).*/\1/p' CMakeLists.txt)
[[ -n "$VERSION" ]] || { echo "ERROR: could not read the version from CMakeLists.txt" >&2; exit 1; }

echo "Building Contour $VERSION..."
cmake -B build -DCMAKE_BUILD_TYPE=Release -DCONTOUR_INSTALL=OFF > /dev/null
cmake --build build --target Contour_VST3 Contour_AU Contour_Standalone ContourTest -j "$(sysctl -n hw.ncpu)" > /dev/null
./build/ContourTest_artefacts/Release/ContourTest | tail -1

ART=build/Contour_artefacts/Release
STAGE=dist/Contour
ZIP="dist/Contour-$VERSION-macOS-universal.zip"
rm -rf dist && mkdir -p "$STAGE"
ditto "$ART/VST3/Contour.vst3" "$STAGE/Contour.vst3"
ditto "$ART/AU/Contour.component" "$STAGE/Contour.component"
ditto "$ART/Standalone/Contour.app" "$STAGE/Contour.app"

echo "Signing as $IDENTITY..."
codesign --force --sign "$IDENTITY" --options runtime --timestamp "$STAGE/Contour.vst3"
codesign --force --sign "$IDENTITY" --options runtime --timestamp "$STAGE/Contour.component"
codesign --force --sign "$IDENTITY" --options runtime --timestamp \
    --entitlements Scripts/Standalone.entitlements "$STAGE/Contour.app"
for b in "$STAGE"/Contour.*; do codesign --verify --strict --deep "$b"; done

echo "Notarizing (this takes a few minutes)..."
(cd dist && ditto -c -k --norsrc --keepParent Contour upload.zip)
xcrun notarytool submit dist/upload.zip \
    --key "$API_KEY_FILE" --key-id "$API_KEY_ID" --issuer "$API_ISSUER_ID" --wait
rm dist/upload.zip

echo "Stapling..."
for b in "$STAGE"/Contour.*; do xcrun stapler staple -q "$b"; done

(cd dist && ditto -c -k --norsrc --keepParent Contour "$(basename "$ZIP")")
echo "Done: $ZIP"
