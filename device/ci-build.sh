#!/bin/bash
# Release build. Runs INSIDE a debian:buster (amd64) container, from the repository root.
# Installs the build dependencies, fetches the pinned FiiO SDK, builds the app and packages
# dist/disc-albums-<version>.zip, which unzips at the root of the microSD as apps/disc_albums/.
#
#   docker run --rm --platform linux/amd64 -v "$PWD":/work -w /work -e VERSION=v1.0.0 \
#       debian:buster bash device/ci-build.sh
set -euo pipefail

VERSION="${VERSION:-dev}"
SDK_REPO="https://github.com/GoldMinerFangFish/snowsky_disc_third_party_application"
SDK_COMMIT="6289c1dde513f51773eb4c9e9f6382515e772755"   # SDK version the app was tested with
SDK_DIR="${SDK_DIR:-/tmp/fiio-sdk}"

echo "::group::Build dependencies"
sed -i 's|deb.debian.org|archive.debian.org|g; s|security.debian.org|archive.debian.org|g; /buster-updates/d' /etc/apt/sources.list
apt-get -o Acquire::Check-Valid-Until=false update -qq
apt-get install -y -qq --no-install-recommends make git ca-certificates file zip unzip \
    libisl19 libmpc3 libmpfr6 libgmp10 zlib1g >/dev/null
echo "::endgroup::"

echo "::group::FiiO SDK ${SDK_COMMIT:0:7}"
if [ ! -d "$SDK_DIR/.git" ]; then
    git init -q "$SDK_DIR"
    git -C "$SDK_DIR" fetch -q --depth 1 "$SDK_REPO" "$SDK_COMMIT"
    git -C "$SDK_DIR" checkout -q FETCH_HEAD
fi
echo "::endgroup::"

echo "::group::Build $VERSION"
make -C device clean >/dev/null
make -C device package SDK="$SDK_DIR" VERSION="$VERSION"
file device/build/disc_albums
GLIBC=$("$SDK_DIR/toolchain/bin/mips-linux-gnu-readelf" -V device/build/disc_albums | grep -o "GLIBC_[0-9.]*" | sort -uV | tail -1)
echo "highest glibc symbol: $GLIBC (the firmware has 2.29)"
echo "::endgroup::"

mkdir -p dist
ZIP="dist/disc-albums-${VERSION}.zip"
rm -f "$ZIP"
(cd device/build/tfcard && zip -qr -X "../../../$ZIP" apps)
(cd dist && sha256sum "$(basename "$ZIP")" > "$(basename "$ZIP").sha256")
unzip -l "$ZIP"
echo "package: $ZIP"
