#!/usr/bin/env bash
# Build the release package: clean build, verify, copy to release/,
# and write its SHA-256 checksum.
#
# Usage: bash scripts/package.sh [tag]
#   tag   release tag used in the artifact name (default: $RELEASE_TAG or v1.0.3)
#         -> release/Litch-<tag>.pkg + release/Litch-<tag>.pkg.sha256
#
# Works on WSL2 (Windows dotnet PkgTool when available) and on Linux hosts
# (toolchain bin/linux/PkgTool.Core; needs libssl1.1 in LD_LIBRARY_PATH when
# the bundled runtime requires it).
set -euo pipefail
cd "$(dirname "$0")/.."

RELEASE_TAG="${1:-${RELEASE_TAG:-v1.0.3}}"
RELEASE_NAME="Litch-${RELEASE_TAG}"
ARTIFACT="release/${RELEASE_NAME}.pkg"
TOOLCHAIN="${OO_PS4_TOOLCHAIN:-$HOME/Code/ps4-toolchain}"

echo "==> clean build"
make clean >/dev/null
make > /tmp/litch-package-build.log 2>&1 || { tail -30 /tmp/litch-package-build.log; exit 1; }

mkdir -p release
rm -f release/Litch-*.pkg release/Litch-*.pkg.sha256
cp build/Litch.pkg "$ARTIFACT"

echo "==> verify package"
WIN_DOTNET="/mnt/c/Program Files/dotnet/dotnet.exe"
WIN_DLL="$TOOLCHAIN/bin/windows/PkgTool.Core.dll"
LINUX_PKGTOOL="$TOOLCHAIN/bin/linux/PkgTool.Core"
if [ "${PKGTOOL_MODE:-auto}" != "linux" ] && [ -x "$WIN_DOTNET" ] && [ -f "$WIN_DLL" ]; then
  WIN_DLL_PATH=$(wslpath -w "$WIN_DLL")
  run_pkgtool() {
    WSLENV=DOTNET_ROLL_FORWARD DOTNET_ROLL_FORWARD=LatestMajor \
      "$WIN_DOTNET" "$WIN_DLL_PATH" "$@"
  }
elif [ -x "$LINUX_PKGTOOL" ]; then
  echo "using Linux PkgTool.Core: $LINUX_PKGTOOL"
  run_pkgtool() {
    DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1 "$LINUX_PKGTOOL" "$@"
  }
else
  echo "ERROR: no PkgTool.Core found (need Windows dotnet + $WIN_DLL or $LINUX_PKGTOOL)" >&2
  exit 1
fi

run_pkgtool pkg_validate "$ARTIFACT" > /tmp/litch-pkg-validate.log 2>&1 || {
  cat /tmp/litch-pkg-validate.log
  echo "ERROR: pkg_validate failed"
  exit 1
}
echo "pkg_validate: OK"

rm -rf build/verify-tmp
mkdir -p build/verify-tmp
run_pkgtool pkg_extract "$ARTIFACT" "build/verify-tmp" > /tmp/litch-pkg-extract.log 2>&1 || {
  cat /tmp/litch-pkg-extract.log
  echo "ERROR: pkg_extract failed"
  exit 1
}
EXTRACTED=$(find build/verify-tmp -name eboot.bin | head -1)
if [ -z "$EXTRACTED" ]; then
  echo "ERROR: eboot.bin not found in extracted package" >&2
  cat /tmp/litch-pkg-extract.log
  exit 1
fi
STAGE_HASH=$(sha256sum build/stage/eboot.bin | cut -d' ' -f1)
EXTRACT_HASH=$(sha256sum "$EXTRACTED" | cut -d' ' -f1)
echo "stage eboot sha256:    $STAGE_HASH"
echo "extracted eboot sha256: $EXTRACT_HASH"
[ "$STAGE_HASH" = "$EXTRACT_HASH" ] || { echo "ERROR: eboot hash mismatch"; exit 1; }
rm -rf build/verify-tmp

( cd release && sha256sum "${RELEASE_NAME}.pkg" > "${RELEASE_NAME}.pkg.sha256" )
echo "==> release artifacts:"
ls -lh release/
cat "release/${RELEASE_NAME}.pkg.sha256"
