#!/usr/bin/env bash
# Build the release package: clean build, verify, copy to release/,
# and write its SHA-256 checksum. Run from WSL2 (Ubuntu) on the
# Windows host, same environment as the normal Makefile build.
set -euo pipefail
cd "$(dirname "$0")/.."

RELEASE_NAME="Litch-v1.0.1"
ARTIFACT="release/${RELEASE_NAME}.pkg"

echo "==> clean build"
make clean >/dev/null
make > /tmp/litch-package-build.log 2>&1 || { tail -30 /tmp/litch-package-build.log; exit 1; }

mkdir -p release
rm -f release/Litch-v*.pkg release/Litch-v*.pkg.sha256
cp build/Litch.pkg "$ARTIFACT"

echo "==> verify package"
DLL="$HOME/Code/ps4-toolchain/bin/windows/PkgTool.Core.dll"
if [ -x "/mnt/c/Program Files/dotnet/dotnet.exe" ] && [ -f "$DLL" ]; then
  WIN_DLL=$(wslpath -w "$DLL")
  run_pkgtool() {
    WSLENV=DOTNET_ROLL_FORWARD DOTNET_ROLL_FORWARD=LatestMajor \
      "/mnt/c/Program Files/dotnet/dotnet.exe" "$WIN_DLL" "$@"
  }
  run_pkgtool pkg_validate "$ARTIFACT" > /tmp/litch-pkg-validate.log 2>&1
  head -2 /tmp/litch-pkg-validate.log
  rm -rf build/verify-tmp
  mkdir -p build/verify-tmp
  run_pkgtool pkg_extract "$ARTIFACT" "build/verify-tmp" > /tmp/litch-pkg-extract.log 2>&1 || {
    cat /tmp/litch-pkg-extract.log
    echo "ERROR: pkg_extract failed"
    exit 1
  }
  EXTRACTED=$(find build/verify-tmp -name eboot.bin | head -1)
  STAGE_HASH=$(sha256sum build/stage/eboot.bin | cut -d' ' -f1)
  EXTRACT_HASH=$(sha256sum "$EXTRACTED" | cut -d' ' -f1)
  echo "stage eboot sha256:    $STAGE_HASH"
  echo "extracted eboot sha256: $EXTRACT_HASH"
  [ "$STAGE_HASH" = "$EXTRACT_HASH" ] || { echo "ERROR: eboot hash mismatch"; exit 1; }
  rm -rf build/verify-tmp
else
  echo "WARNING: windows dotnet PkgTool not found; skipping pkg verification"
fi

( cd release && sha256sum "${RELEASE_NAME}.pkg" > "${RELEASE_NAME}.pkg.sha256" )
echo "==> release artifacts:"
ls -lh release/
cat "release/${RELEASE_NAME}.pkg.sha256"
