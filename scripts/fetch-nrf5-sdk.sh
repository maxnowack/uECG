#!/bin/sh
# Fetches the pinned nRF5 SDK (with SoftDevice S132 7.2.0) into
# ./nrf5_sdk, checked by SHA-256, and leaves it unchanged
# (workspace docs/adr/0011-nordic-softdevice-and-secure-dfu.md).
# The hash was taken on 2026-12-16 from Nordic's download; Nordic publishes none.
set -eu
cd "$(dirname "$0")/.."
VERSION=17.1.0_ddde560
SHA256=5bfe38e744c39fd7f30e10077ba12df306ef91f368894795d6a3e7a62dc68061
URL="https://nsscprodmedia.blob.core.windows.net/prod/software-and-other-downloads/sdks/nrf5/binaries/nrf5_sdk_${VERSION}.zip"
DEST=nrf5_sdk
if [ -f "$DEST/.version" ] && [ "$(cat "$DEST/.version")" = "$VERSION" ]; then
	echo "nRF5 SDK $VERSION present"; exit 0
fi
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
if [ -n "${NRF5_SDK_ZIP:-}" ]; then cp "$NRF5_SDK_ZIP" "$tmp/sdk.zip"; else curl -sSfL -o "$tmp/sdk.zip" "$URL"; fi
echo "$SHA256  $tmp/sdk.zip" | shasum -a 256 -c - >/dev/null
unzip -q "$tmp/sdk.zip" -d "$tmp"
rm -rf "$DEST"
mv "$tmp/nRF5_SDK_$VERSION" "$DEST"
echo "$VERSION" > "$DEST/.version"
echo "nRF5 SDK $VERSION fetched"
