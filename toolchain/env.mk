# Litch — toolchain variables & package identity (Phase 0)
#
# Toolchain: stock OpenOrbis (one of the plan §13.1 / D2 candidates).
# The final ps4-kit vs OpenOrbis decision was closed in Spike S1 (Phase 1);
# Phase 0 uses OpenOrbis because it was already installed & proven to build
# the hello-world fpkg on this machine.
#
# OO_PS4_TOOLCHAIN should ideally be exported in the WSL shell, e.g.:
#   export OO_PS4_TOOLCHAIN=$HOME/Code/ps4-toolchain
# When not exported, the fallback below applies if that path exists.

ifeq ($(strip $(OO_PS4_TOOLCHAIN)),)
ifneq ($(wildcard $(HOME)/Code/ps4-toolchain/include/orbis/libkernel.h),)
OO_PS4_TOOLCHAIN := $(HOME)/Code/ps4-toolchain
endif
endif

# Package identity (owner-chosen, Dec 2026; replaces the PKGD00001
# placeholder. A title-id change installs as a new app alongside the
# old placeholder build.)
TITLE       := Litch
# Single version source: semver, also passed to the code as
# -DLITCH_VERSION so the updater can compare itself with the latest
# GitHub release tag (v1.2.3 -> 1.2.3).
VERSION     := 1.1.0
UPDATE_REPO := cnsllg/litch
TITLE_ID    := LTCH00001
CONTENT_ID  := IV0000-LTCH00001_00-LITCH00000000000

# Libraries linked into the ELF
LIBS        := -lc -lkernel -lc++ -lSceVideoOut -lScePad -lSceUserService -lSceSystemService

# .pkg creation mode from pkg.gp4:
#   auto            -> windows-dotnet when Windows dotnet.exe is found
#                      (WSL2 on a Windows host), otherwise linux
#   windows-dotnet  -> the toolchain PkgTool.Core.dll (bin/windows) run via
#                      Windows dotnet with DOTNET_ROLL_FORWARD=LatestMajor.
#                      Required on Ubuntu 24.04 because Linux PkgTool.Core
#                      (old .NET runtime) fails: "No usable version of libssl".
#   linux           -> Linux PkgTool.Core (bin/linux), for Linux hosts whose
#                      .NET runtime is OpenSSL-compatible.
PKGTOOL_MODE ?= auto

# Process authority id baked into the SELF. The stock homebrew value
# (…11) is refused by sceAppInstUtilAppInstallPkg (0x80020012); an
# experiment with ShellCore's value (…10) was refused as well and is
# reverted (a non-ShellCore process running with its authority is not a
# supported state).
PROCESS_AUTH_ID ?= 0x3800000000000011
