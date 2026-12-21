# Entorno de compilación para el Snowsky Disc: Debian 10 (glibc 2.28), como pide el SDK de FiiO.
FROM --platform=linux/amd64 debian:buster
RUN sed -i 's|deb.debian.org|archive.debian.org|g; s|security.debian.org|archive.debian.org|g; /buster-updates/d' /etc/apt/sources.list \
 && apt-get -o Acquire::Check-Valid-Until=false update \
 && apt-get install -y --no-install-recommends make git ca-certificates file python3 libisl19 libmpc3 libmpfr6 libgmp10 zlib1g \
 && rm -rf /var/lib/apt/lists/*
WORKDIR /work
