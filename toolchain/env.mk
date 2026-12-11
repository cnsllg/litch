# Litch — variabel toolchain & identitas paket (Fase 0)
#
# Toolchain: OpenOrbis stok (salah satu kandidat plan §13.1 / D2).
# Keputusan final ps4-kit vs OpenOrbis ditutup di Spike S1 (Fase 1);
# Fase 0 memakai OpenOrbis karena sudah terinstall & terbukti membangun
# fpkg hello-world di mesin ini.
#
# OO_PS4_TOOLCHAIN idealnya di-export di shell WSL, mis:
#   export OO_PS4_TOOLCHAIN=$HOME/Code/ps4-toolchain
# Bila belum ter-export, fallback di bawah dipakai bila path tsb ada.

ifeq ($(strip $(OO_PS4_TOOLCHAIN)),)
ifneq ($(wildcard $(HOME)/Code/ps4-toolchain/include/orbis/libkernel.h),)
OO_PS4_TOOLCHAIN := $(HOME)/Code/ps4-toolchain
endif
endif

# Identitas paket placeholder (keputusan D4: ID final sebelum Fase 10)
TITLE       := Litch
VERSION     := 0.02
TITLE_ID    := PKGD00001
CONTENT_ID  := IV0000-PKGD00001_00-LITCH00000000000

# Library yang ditautkan ke ELF
LIBS        := -lc -lkernel -lc++ -lSceVideoOut -lScePad -lSceUserService

# Mode pembuatan .pkg dari pkg.gp4:
#   auto            -> windows-dotnet bila dotnet.exe Windows ditemukan
#                      (WSL2 di host Windows), selain itu linux
#   windows-dotnet  -> PkgTool.Core.dll (bin/windows toolchain) dijalankan
#                      dotnet Windows dengan DOTNET_ROLL_FORWARD=LatestMajor.
#                      Diperlukan di Ubuntu 24.04 karena PkgTool.Core Linux
#                      (runtime .NET lama) gagal: "No usable version of libssl".
#   linux           -> PkgTool.Core Linux (bin/linux), untuk host Linux yang
#                      runtime .NET-nya kompatibel OpenSSL.
PKGTOOL_MODE ?= auto
