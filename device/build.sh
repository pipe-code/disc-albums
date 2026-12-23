#!/bin/sh
# Compila la app para el Snowsky Disc dentro de Docker (Debian 10 amd64 + toolchain MIPS del SDK de FiiO).
# - El SDK vive en el volumen "disc-sdk" (sistema de archivos Linux: evita los choques de mayúsculas de macOS).
# - El código se envía al contenedor con tar y el paquete vuelve igual, así no hace falta que Docker tenga
#   acceso a la carpeta del proyecto (macOS protege Documentos, Escritorio, etc.).
# Uso: device/build.sh   →   device/build/tfcard/apps/disc_albums
set -e
cd "$(dirname "$0")/.."
docker image inspect disc-build >/dev/null 2>&1 || docker build --platform linux/amd64 --load -t disc-build - < device/Dockerfile
docker volume inspect disc-sdk >/dev/null 2>&1 || docker volume create disc-sdk >/dev/null

rm -rf device/build
mkdir -p device/build
tar -cf - src device/Makefile device/*.c device/*.h device/app.json device/icon.png device/bt.sh \
| docker run --rm -i --platform linux/amd64 -v disc-sdk:/sdk disc-build sh -c '
    set -e
    [ -d /sdk/.git ] || git clone -q --depth 1 https://github.com/GoldMinerFangFish/snowsky_disc_third_party_application /sdk
    mkdir -p /work && cd /work && tar -xf -
    cd device && make -s package >&2
    file build/disc_albums >&2
    /sdk/toolchain/bin/mips-linux-gnu-readelf -V build/disc_albums | grep -o "GLIBC_[0-9.]*" | sort -uV | tail -1 >&2
    tar -cf - -C build tfcard disc_albums' \
| tar -xf - -C device/build
echo "paquete: device/build/tfcard/apps/disc_albums"
