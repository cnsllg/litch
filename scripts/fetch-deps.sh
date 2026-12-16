#!/usr/bin/env bash
# Litch Spike S1: download pinned dependency tarballs + SHA-256 verification.
# Cache in ${LITCH_BUILD:-$HOME/litch-build}/src (outside the repo, like
# OrbisWeb's ~/wisp-build pattern: the build tree stays off the Windows drive).
# Used by scripts/build-aria2.sh; can also be run on its own:
#   bash scripts/fetch-deps.sh
set -euo pipefail

LITCH_BUILD="${LITCH_BUILD:-$HOME/litch-build}"
DEPS_SRC="${DEPS_SRC:-$LITCH_BUILD/src}"
mkdir -p "$DEPS_SRC"

fetch_dep() {  # fetch_dep <file> <sha256> <url>
    local file="$DEPS_SRC/$1" sum="$2" url="$3"
    if [ ! -f "$file" ]; then
        echo "Downloading $1 ..."
        curl -fL --retry 3 -o "$file.part" "$url"
        mv "$file.part" "$file"
    fi
    echo "$sum  $file" | sha256sum -c --quiet - || { echo "CHECKSUM MISMATCH: $file" >&2; return 1; }
    echo "OK  $1"
}

fetch_all_deps() {
    fetch_dep aria2-1.37.0.tar.xz 60a420ad7085eb616cb6e2bdf0a7206d68ff3d37fb5a956dc44242eb2f79b66b \
        https://github.com/aria2/aria2/releases/download/release-1.37.0/aria2-1.37.0.tar.xz
    fetch_dep openssl-3.5.0.tar.gz 344d0a79f1a9b08029b0744e2cc401a43f9c90acd1044d09a530b4885a8e9fc0 \
        https://github.com/openssl/openssl/releases/download/openssl-3.5.0/openssl-3.5.0.tar.gz
    fetch_dep zlib-1.3.1.tar.gz 9a93b2b7dfdac77ceba5a558a580e74667dd6fede4585b91eefb60f03b72df23 \
        https://github.com/madler/zlib/releases/download/v1.3.1/zlib-1.3.1.tar.gz
    fetch_dep expat-2.7.1.tar.xz 354552544b8f99012e5062f7d570ec77f14b412a3ff5c7d8d0dae62c0d217c30 \
        https://github.com/libexpat/libexpat/releases/download/R_2_7_1/expat-2.7.1.tar.xz
    fetch_dep curl-8.12.1.tar.gz 7b40ea64947e0b440716a4d7f0b7aa56230a5341c8377d7b609649d4aea8dbcf \
        https://curl.se/download/curl-8.12.1.tar.gz
}

if [[ "${BASH_SOURCE[0]}" == "${0}" ]]; then
    fetch_all_deps
fi
