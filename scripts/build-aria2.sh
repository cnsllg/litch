#!/usr/bin/env bash
# Litch Spike S1: build static libaria2 (aria2 1.37.0) for PS4.
#
# Adapted from OrbisWeb/Wisp (GPLv2, iHaiDeeZ) scripts/build-aria2.sh,
# simplified for the stock OpenOrbis toolchain + host clang (instead of the
# ps4-kit sysroot): ps4-cc/ps4-c++ wrappers generated in the build cache, PS4 patches
# live in toolchain/patches/aria2/; dependencies (OpenSSL 3.5.0, zlib
# 1.3.1, expat 2.7.1) are built from source for the PS4 target.
#
# Results (all outside the repo, default ~/litch-build):
#   sysroot/   include/lib openssl+zlib+expat (statis), lib/pkgconfig/*.pc
#   aria2/     include/aria2/aria2.h, lib/libaria2.a, lib/pkgconfig/libaria2.pc
#
# Pemakaian:
#   bash scripts/build-aria2.sh           # all (deps + aria2)
#   bash scripts/build-aria2.sh deps      # only zlib/expat/openssl
#   bash scripts/build-aria2.sh aria2     # only aria2 (deps already built)
# Log: ~/litch-build/logs/{openssl,aria2}.log
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
source "$REPO_ROOT/scripts/fetch-deps.sh"

SRC="$LITCH_BUILD/src"
SYSROOT="${LITCH_SYSROOT:-$LITCH_BUILD/sysroot}"
PREFIX="$LITCH_BUILD/aria2"
DEPS_BUILD="$LITCH_BUILD/build/deps"
ARIA2_BUILD="$LITCH_BUILD/build/aria2"
LOGS="$LITCH_BUILD/logs"
BIN_DIR="$LITCH_BUILD/host-tools/bin"
OO="${OPENORBIS_PATH:-${OO_PS4_TOOLCHAIN:-$HOME/Code/ps4-toolchain}}"
HOST_TRIPLE=x86_64-pc-freebsd12
CA_BUNDLE=/app0/data/cacert.pem
JOBS=$(( $(nproc) < 6 ? $(nproc) : 6 ))
mkdir -p "$SRC" "$SYSROOT/lib/pkgconfig" "$DEPS_BUILD" "$LOGS" "$BIN_DIR"

# --- compiler wrappers -------------------------------------------------------
# ps4-cc/ps4-c++: compile for the PS4 target; when linking, produce a PS4 executable
# PS4 with the OpenOrbis runtime (crt1.o + link.x), like the toolchain samples.
# ps4-c++ is a symlink to the same script; the file name selects the language.
make_wrappers() {
    cat > "$BIN_DIR/ps4-cc" <<'WRAPPER'
#!/usr/bin/env bash
OO="${OO_PS4_TOOLCHAIN:-${OPENORBIS_PATH:-$HOME/Code/ps4-toolchain}}"
SYSROOT="${LITCH_SYSROOT:-$HOME/litch-build/sysroot}"
lang_cxx=0
[[ "$(basename "$0")" == *++ ]] && lang_cxx=1
compile_only=0
for a in "$@"; do
    case "$a" in -c|-E|-S|-M|-MM|--version|-dumpversion|-dumpmachine|-print-*) compile_only=1 ;; esac
done
[ "$*" = "-v" ] && compile_only=1
if (( lang_cxx )); then
    cc=clang++
    cxxflags=(-nostdinc++ -isystem "$OO/include/c++/v1")
else
    cc=clang
    cxxflags=()
fi
base=(--target=x86_64-pc-freebsd12-elf -D_GNU_SOURCE -D__PS4__ -D__OPENORBIS__ -D__ORBIS__ -DPS4
      -D__BSD_VISIBLE -D_BSD_SOURCE -fPIC -funwind-tables -march=btver2
      -isysroot "$OO" -nostdlibinc -isystem "$SYSROOT/include" -isystem "$OO/include")
# C code as generic Unix (Wisp pattern): without __FreeBSD__ so it is not
# steered to FreeBSD libc calls that musl headers lack.
(( lang_cxx )) || base+=(-U__FreeBSD__)
if (( compile_only )) || (( $# == 0 )); then
    exec "$cc" "${cxxflags[@]}" "${base[@]}" "$@"
fi
for a in "$@"; do
    if [ "$a" = "-shared" ]; then
        out=""; prev=""
        for b in "$@"; do [ "$prev" = "-o" ] && out="$b"; prev="$b"; done
        [ -n "$out" ] && : > "$out"
        exit 0
    fi
done
cxxlibs=()
if (( lang_cxx )); then
    cxxlibs=("$OO/lib/libc++.a" "$OO/lib/libc++abi.a" "$OO/lib/libunwind.a")
fi
exec "$cc" "${cxxflags[@]}" "${base[@]}" -fuse-ld=lld -nostdlib \
    -Wl,-m,elf_x86_64 -Wl,-pie -Wl,--script,"$OO/link.x" -Wl,--eh-frame-hdr \
    -L"$SYSROOT/lib" -L"$OO/lib" \
    "$@" \
    -Wl,--start-group "${cxxlibs[@]}" -lkernel -lc -lSceLibcInternal -lSceNet \
    "$OO/lib/libclang_rt.builtins-x86_64.a" -Wl,--end-group \
    "$OO/lib/crt1.o"
WRAPPER
    chmod +x "$BIN_DIR/ps4-cc"
    ln -sf ps4-cc "$BIN_DIR/ps4-c++"
    # Triple-prefixed names for OpenSSL --cross-compile-prefix.
    ln -sf ps4-cc "$BIN_DIR/x86_64-pc-freebsd12-elf-gcc"
    ln -sf ps4-cc "$BIN_DIR/x86_64-pc-freebsd12-elf-cc"
    ln -sf ps4-c++ "$BIN_DIR/x86_64-pc-freebsd12-elf-g++"
    ln -sf ps4-c++ "$BIN_DIR/x86_64-pc-freebsd12-elf-c++"
    printf '#!/usr/bin/env bash\nexec llvm-ar-18 "$@"\n' > "$BIN_DIR/x86_64-pc-freebsd12-elf-ar"
    printf '#!/usr/bin/env bash\nexec llvm-ranlib-18 "$@"\n' > "$BIN_DIR/x86_64-pc-freebsd12-elf-ranlib"
    printf '#!/usr/bin/env bash\nexec ld.lld "$@"\n' > "$BIN_DIR/x86_64-pc-freebsd12-elf-ld"
    chmod +x "$BIN_DIR"/x86_64-pc-freebsd12-elf-*
    export PATH="$BIN_DIR:$PATH"
    # PS4 overlay header (sys/event.h does not exist in OpenOrbis; kqueue lives
    # in libkernel). Installed into the sysroot before any configure step.
    mkdir -p "$SYSROOT/include/sys"
    cp "$REPO_ROOT/toolchain/overlay/sys/event.h" "$SYSROOT/include/sys/event.h"
}

# --- helpers -----------------------------------------------------------------
unpack() {  # unpack <tarball> <dir>: $SRC/<dir>, unpack sekali
    [ -d "$SRC/$2" ] || {
        mkdir -p "$SRC/.tmp.$2"
        tar xf "$SRC/$1" -C "$SRC/.tmp.$2"
        mv "$SRC/.tmp.$2/"* "$SRC/$2"
        rmdir "$SRC/.tmp.$2"
    }
}

write_pc() {  # write_pc <name> <version> <libs> [requires.private]
    cat > "$SYSROOT/lib/pkgconfig/$1.pc" <<EOF
prefix=$SYSROOT
exec_prefix=\${prefix}
libdir=\${exec_prefix}/lib
includedir=\${prefix}/include
Name: $1
Description: $1 (Litch, PS4 static)
Version: $2
Requires.private: ${4:-}
Libs: -L\${libdir} $3
Libs.private: $3
Cflags: -I\${includedir}
EOF
}

cmake_dep() {  # cmake_dep <name> <srcdir> [options...]
    local name=$1 src=$2; shift 2
    rm -rf "$DEPS_BUILD/$name"
    cmake -S "$src" -B "$DEPS_BUILD/$name" \
        -DCMAKE_TOOLCHAIN_FILE="$REPO_ROOT/toolchain/ps4-cross.cmake" \
        -DPS4_SYSROOT="$SYSROOT" -DOPENORBIS_PATH="$OO" \
        -DCMAKE_INSTALL_PREFIX="$SYSROOT" -DCMAKE_INSTALL_LIBDIR=lib \
        -DBUILD_SHARED_LIBS=OFF -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_POLICY_VERSION_MINIMUM=3.5 "$@"
    cmake --build "$DEPS_BUILD/$name" -j"$JOBS"
    cmake --install "$DEPS_BUILD/$name"
}

# --- dependencies ---------------------------------------------------------------
b_zlib() {
    unpack zlib-1.3.1.tar.gz zlib-1.3.1
    cmake_dep zlib "$SRC/zlib-1.3.1" -DZLIB_BUILD_EXAMPLES=OFF
    # CMake zlib installs libzlibstatic.a; align it with the -lz name in the .pc file
    [ -f "$SYSROOT/lib/libzlibstatic.a" ] && ln -sf libzlibstatic.a "$SYSROOT/lib/libz.a"
    [ -f "$SYSROOT/lib/pkgconfig/zlib.pc" ] || write_pc zlib 1.3.1 -lz
}

b_expat() {
    unpack expat-2.7.1.tar.xz expat-2.7.1
    # XML_POOR_ENTROPY: the CMake entropy check cannot link cross-static;
    # only expat's billion-laughs salt is affected (TODO Phase 6: real getrandom).
    cmake_dep expat "$SRC/expat-2.7.1" \
        -DEXPAT_BUILD_TOOLS=OFF -DEXPAT_BUILD_EXAMPLES=OFF -DEXPAT_BUILD_TESTS=OFF \
        -DEXPAT_BUILD_DOCS=OFF -DEXPAT_SHARED_LIBS=OFF -DEXPAT_BUILD_FUZZERS=OFF \
        -DEXPAT_WITH_GETRANDOM=OFF -DCMAKE_C_FLAGS=-DXML_POOR_ENTROPY
    [ -f "$SYSROOT/lib/pkgconfig/expat.pc" ] || write_pc expat 2.7.1 -lexpat
}

b_openssl() {
    # Small PS4 patch (patch sha stamp: changed -> unpack again from the tarball)
    local stamp
    stamp=$(sha256sum "$REPO_ROOT/toolchain/patches/openssl/0001-strerror_r-posix.patch" | cut -d' ' -f1)
    if [ "$(cat "$SRC/openssl-3.5.0/.litch-patched" 2>/dev/null)" != "$stamp" ]; then
        rm -rf "$SRC/openssl-3.5.0"
        unpack openssl-3.5.0.tar.gz openssl-3.5.0
        patch -d "$SRC/openssl-3.5.0" -p1 --forward --no-backup-if-mismatch \
            < "$REPO_ROOT/toolchain/patches/openssl/0001-strerror_r-posix.patch"
        echo "$stamp" > "$SRC/openssl-3.5.0/.litch-patched"
    fi
    rm -rf "$DEPS_BUILD/openssl"; mkdir -p "$DEPS_BUILD/openssl"
    cd "$DEPS_BUILD/openssl"
    env PATH="$BIN_DIR:$PATH" CFLAGS="-O2" \
        "$SRC/openssl-3.5.0/Configure" BSD-x86_64 \
        --cross-compile-prefix=x86_64-pc-freebsd12-elf- \
        --prefix="$SYSROOT" --libdir=lib --openssldir="$SYSROOT/ssl" \
        no-shared no-module no-apps no-tests no-docs no-asm no-devcryptoeng
    make -j"$JOBS" build_libs
    make install_dev
    cd - >/dev/null
}

b_curl() {  # Static libcurl for http_fetcher (Phase 3): HTTP(S) only, our OpenSSL
    unpack curl-8.12.1.tar.gz curl-8.12.1
    cmake_dep curl "$SRC/curl-8.12.1" \
        -DPS4_CC_WRAPPER="$BIN_DIR/ps4-cc" -DPS4_CXX_WRAPPER="$BIN_DIR/ps4-c++" \
        -DCURL_USE_OPENSSL=ON -DCURL_USE_GNUTLS=OFF \
        -DOPENSSL_ROOT_DIR="$SYSROOT" -DOPENSSL_USE_STATIC_LIBS=TRUE \
        -DBUILD_STATIC_LIBS=ON \
        -DCURL_DISABLE_TESTS=ON -DBUILD_TESTING=OFF \
        -DCURL_DISABLE_LDAP=ON -DCURL_DISABLE_LDAPS=ON \
        -DCURL_DISABLE_IDN=ON -DUSE_LIBIDN2=OFF \
        -DCURL_USE_LIBSSH2=OFF -DUSE_LIBSSH2=OFF \
        -DCURL_BROTLI=OFF -DCURL_ZSTD=OFF \
        -DUSE_NGHTTP2=OFF -DCURL_USE_LIBPSL=OFF \
        -DENABLE_UNICODE=OFF -DHAVE_STROPTS_H=OFF \
        -DENABLE_THREADED_RESOLVER=OFF
    [ -f "$SYSROOT/lib/libcurl.a" ] || { echo "libcurl.a was not installed into the sysroot"; return 1; }
}

# --- aria2 ---------------------------------------------------------------------
COMMON_OPTS=(--enable-libaria2 --disable-shared --enable-static --disable-nls --disable-rpath
    --enable-ssl --enable-bittorrent --enable-metalink --disable-websocket
    --with-openssl --without-gnutls --without-libnettle --without-libgmp --without-libgcrypt
    --without-appletls --without-wintls
    --with-libz --with-libexpat --without-libxml2 --without-sqlite3 --without-libssh2 --without-libcares
    --without-libuv --without-tcmalloc --without-jemalloc)

PATCH_FILE="$REPO_ROOT/toolchain/patches/aria2/0001-aria2-1.37.0-ps4.patch"

source_tree_aria2() {
    local stamp
    stamp=$(sha256sum "$PATCH_FILE" | cut -d' ' -f1)
    [ "$(cat "$SRC/aria2/.litch-patched" 2>/dev/null)" = "$stamp" ] && return 0
    rm -rf "$SRC/aria2" "$SRC/.tmp.aria2"; mkdir -p "$SRC/.tmp.aria2"
    tar xf "$SRC/aria2-1.37.0.tar.xz" -C "$SRC/.tmp.aria2"
    mv "$SRC/.tmp.aria2/aria2-1.37.0" "$SRC/aria2"; rmdir "$SRC/.tmp.aria2"
    patch -d "$SRC/aria2" -p1 --forward --no-backup-if-mismatch < "$PATCH_FILE"
    echo "$stamp" > "$SRC/aria2/.litch-patched"
}

check_config() {  # backends configure must select (or must not select)
    local h=$1 m bad=0
    for m in ENABLE_SSL HAVE_OPENSSL USE_OPENSSL_MD HAVE_EVP_DIGESTINIT_EX HAVE_EVP_SHA256 HAVE_ZLIB \
             HAVE_LIBEXPAT ENABLE_METALINK ENABLE_XML_RPC ENABLE_BITTORRENT HAVE_POLL HAVE_GETADDRINFO; do
        grep -q "^#define $m 1" "$h" || { echo "config.h: $m missing" >&2; bad=1; }
    done
    for m in HAVE_OLD_OPENSSL HAVE_LIBGNUTLS HAVE_LIBNETTLE HAVE_LIBGMP HAVE_LIBGCRYPT HAVE_LIBXML2 \
             HAVE_SQLITE3 HAVE_LIBSSH2 HAVE_LIBCARES ENABLE_ASYNC_DNS ENABLE_WEBSOCKET ENABLE_NLS; do
        grep -q "^#define $m " "$h" && { echo "config.h: $m unexpected" >&2; bad=1; }
    done
    grep -q "^#define HAVE_KQUEUE 1" "$h" || { echo "config.h: HAVE_KQUEUE missing" >&2; bad=1; }
    for m in HAVE_EPOLL HAVE_FALLOCATE HAVE_POSIX_FALLOCATE HAVE_SOME_FALLOCATE HAVE_POSIX_FADVISE \
             HAVE_GETIFADDRS; do
        grep -q "^#define $m " "$h" && { echo "config.h: $m unexpected (PS4)" >&2; bad=1; }
    done
    return $bad
}

write_libaria2_pc() {
    mkdir -p "$PREFIX/lib/pkgconfig"
    cat > "$PREFIX/lib/pkgconfig/libaria2.pc" <<EOF
prefix=$PREFIX
exec_prefix=\${prefix}
libdir=\${exec_prefix}/lib
includedir=\${prefix}/include
Name: aria2
Description: High speed download utility library (Litch, PS4 static; OpenSSL, zlib, expat)
URL: https://aria2.github.io/
Version: 1.37.0
Requires.private: libssl libcrypto zlib expat
Libs: -L\${libdir} -laria2
Cflags: -I\${includedir}
EOF
}

b_aria2() {
    source_tree_aria2
    rm -rf "$ARIA2_BUILD" "$PREFIX"; mkdir -p "$ARIA2_BUILD"; cd "$ARIA2_BUILD"
    env -u CPPFLAGS -u LDFLAGS -u LIBS PATH="$BIN_DIR:$PATH" \
        CFLAGS="-O2 -g1" CXXFLAGS="-O2 -g1" \
        CC=ps4-cc CXX=ps4-c++ \
        AR=llvm-ar-18 RANLIB=llvm-ranlib-18 NM=llvm-nm-18 STRIP=llvm-strip-18 OBJDUMP=llvm-objdump-18 \
        CC_FOR_BUILD=gcc CPP_FOR_BUILD="gcc -E" \
        PKG_CONFIG=pkg-config PKG_CONFIG_LIBDIR="$SYSROOT/lib/pkgconfig" \
        CPPFLAGS="-I$SYSROOT/include" LDFLAGS="-L$SYSROOT/lib" \
        ac_cv_func_fallocate=no ac_cv_func_posix_fallocate=no ac_cv_func_posix_fadvise=no \
        ac_cv_func_copy_file_range=no ac_cv_func_getifaddrs=no ac_cv_func_epoll_create=no \
        ac_cv_func_inotify_init=no \
        "$SRC/aria2/configure" --host=$HOST_TRIPLE --build=x86_64-pc-linux-gnu \
        --prefix="$PREFIX" --libdir="$PREFIX/lib" "${COMMON_OPTS[@]}" \
        --disable-epoll --with-ca-bundle="$CA_BUNDLE"
    check_config "$ARIA2_BUILD/config.h"
    make -j"$JOBS" -C "$ARIA2_BUILD/src" libaria2.la
    make -C "$ARIA2_BUILD/src" install-libLTLIBRARIES
    make -C "$ARIA2_BUILD/src/includes" install
    rm -f "$PREFIX/lib/libaria2.la"
    write_libaria2_pc
    cd - >/dev/null
    ls -lh "$PREFIX/lib/libaria2.a" "$PREFIX/include/aria2/aria2.h" "$PREFIX/lib/pkgconfig/libaria2.pc"
}

run_logged() {  # run_logged <log> <function>: output to log, tail shown on failure
    local log=$1 rc; shift
    echo "== $1 (log: $log)"
    set +e
    ( set -euo pipefail; "$@" ) > "$log" 2>&1
    rc=$?
    set -e
    if [ $rc -ne 0 ]; then
        echo "!! $1 failed: $log"; tail -40 "$log"; exit 1
    fi
}

fetch_all_deps
make_wrappers
case "${1:-all}" in
    deps)  run_logged "$LOGS/zlib.log" b_zlib
           run_logged "$LOGS/expat.log" b_expat
           run_logged "$LOGS/openssl.log" b_openssl
           run_logged "$LOGS/curl.log" b_curl ;;
    aria2) run_logged "$LOGS/aria2.log" b_aria2 ;;
    curl)  run_logged "$LOGS/curl.log" b_curl ;;
    all)   run_logged "$LOGS/zlib.log" b_zlib
           run_logged "$LOGS/expat.log" b_expat
           run_logged "$LOGS/openssl.log" b_openssl
           run_logged "$LOGS/curl.log" b_curl
           run_logged "$LOGS/aria2.log" b_aria2 ;;
    *) echo "usage: $0 [deps|aria2|all]" >&2; exit 2 ;;
esac
echo "libaria2 done: $PREFIX"
