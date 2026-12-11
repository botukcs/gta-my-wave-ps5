#!/bin/sh
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
SDK=${SDK:-/opt/ps5-payload-sdk}
OPENSSL=${OPENSSL:?Set OPENSSL to the PS5 OpenSSL installation directory}
WORK="$ROOT/.deps"
mkdir -p "$WORK"
cd "$WORK"
if [ ! -d curl-8.24.0 ]; then
    curl -fsSL https://curl.se/download/curl-8.24.0.tar.xz -o curl.tar.xz
    tar xf curl.tar.xz
fi
cd curl-8.24.0
CC="$SDK/bin/prospero-clang" ./configure --host=x86_64-unknown-freebsd \
    --prefix="$WORK/install" --disable-shared --enable-static \
    --with-openssl="$OPENSSL" --without-libpsl --without-zlib \
    --without-brotli --without-zstd --without-libidn2 --without-libssh2 \
    --disable-ldap --disable-ldaps --disable-ftp --disable-file --disable-dict \
    --disable-telnet --disable-tftp --disable-pop3 --disable-imap --disable-smtp \
    --disable-rtsp --disable-gopher --disable-smb --disable-mqtt --disable-manual
make -j"${JOBS:-8}" -C lib
make -C lib install
make -C include install
cp COPYING "$WORK/install/CURL-LICENSE"
