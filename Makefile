# Litch — build aplikasi utama (Fase 2+, OpenOrbis di WSL2/Linux)
#
# Cara pakai (dari WSL):  bash scripts/build-aria2.sh all   (sekali, deps)
#                         make check-toolchain && make clean && make
# Hasil: build/Litch.pkg (+ SHA-256 tercetak).
#
# Pembuatan .pkg: PkgTool.Core Linux gagal di Ubuntu 24.04 ("No usable
# version of libssl") karena runtime .NET lamanya tidak mendukung
# OpenSSL 3. Karena itu mode default `auto` memakai PkgTool.Core.dll
# (bin/windows toolchain) lewat dotnet.exe Windows dengan
# DOTNET_ROLL_FORWARD=LatestMajor bila ditemukan di /mnt/c. Host Linux
# murni dapat memakai PKGTOOL_MODE=linux. Lihat toolchain/env.mk.

include toolchain/env.mk

UNAME_S := $(shell uname -s)
TOOLCHAIN := $(OO_PS4_TOOLCHAIN)
# create-fself membaca env ini langsung (bukan variabel make).
export OO_PS4_TOOLCHAIN := $(TOOLCHAIN)
SAMPLE_DIR := $(TOOLCHAIN)/samples/hello_world
LITCH_BUILD   ?= $(HOME)/litch-build
SYSROOT       := $(LITCH_BUILD)/sysroot
ARIA2_PREFIX  := $(LITCH_BUILD)/aria2

ifeq ($(UNAME_S),Linux)
CC        := clang
CXX       := clang++
LD        := ld.lld
CDIR      := linux
endif
ifeq ($(UNAME_S),Darwin)
CC        := /usr/local/opt/llvm/bin/clang
CXX       := /usr/local/opt/llvm/bin/clang++
LD        := /usr/local/opt/llvm/bin/ld.lld
CDIR      := macos
endif

BUILD_DIR   := build
OBJ_DIR     := $(BUILD_DIR)/obj
STAGE_DIR   := $(BUILD_DIR)/stage
PKGTOOL_DIR := $(BUILD_DIR)/pkgtool-bin
FINAL_PKG   := $(BUILD_DIR)/Litch.pkg
STAGE_PKG   := $(STAGE_DIR)/$(CONTENT_ID).pkg

SRCS_CPP := $(shell find source -name '*.cpp' | sort)
SRCS_C   := $(shell find source -name '*.c' | sort)
OBJS_CPP := $(patsubst source/%.cpp,$(OBJ_DIR)/%.o,$(SRCS_CPP))
OBJS_C   := $(patsubst source/%.c,$(OBJ_DIR)/%.o,$(SRCS_C))
OBJS     := $(OBJS_C) $(OBJS_CPP)

CFLAGS   := --target=x86_64-pc-freebsd12-elf -fPIC -funwind-tables -O2 -c -D_GNU_SOURCE -D__PS4__ -D__OPENORBIS__ -D__ORBIS__ -isysroot $(TOOLCHAIN) -isystem $(TOOLCHAIN)/include -isystem $(SYSROOT)/include -isystem $(ARIA2_PREFIX)/include -isystem source -isystem source/third_party/cJSON
CXXFLAGS := $(CFLAGS) -std=c++17 -pthread -isystem $(TOOLCHAIN)/include/c++/v1
LDFLAGS  := -m elf_x86_64 -pie --script $(TOOLCHAIN)/link.x --eh-frame-hdr -L$(SYSROOT)/lib -L$(ARIA2_PREFIX)/lib -L$(TOOLCHAIN)/lib \
	--start-group $(ARIA2_PREFIX)/lib/libaria2.a $(SYSROOT)/lib/libcurl.a $(SYSROOT)/lib/libssl.a $(SYSROOT)/lib/libcrypto.a $(SYSROOT)/lib/libz.a $(SYSROOT)/lib/libexpat.a --end-group \
	$(LIBS) -lSceNet -lSceNetCtl -lSceSysmodule -lSceFreeType -lSceImeDialog -lpthread $(TOOLCHAIN)/lib/crt1.o

# PkgTool.Core Linux hanya dipakai untuk sfo_* (tanpa kripto); invariant
# mode diperlukan karena ICU tidak ditemukan di sebagian distro.
PKGTOOL_LINUX := DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1 $(TOOLCHAIN)/bin/$(CDIR)/PkgTool.Core

.PHONY: all clean check-toolchain check-deps pkgtool-bin
all: $(FINAL_PKG)

check-toolchain:
	@test -n "$(TOOLCHAIN)" || { echo "ERROR: OO_PS4_TOOLCHAIN belum ter-set dan fallback ~/Code/ps4-toolchain tidak ditemukan. Export dulu: export OO_PS4_TOOLCHAIN=$$HOME/Code/ps4-toolchain"; exit 1; }
	@test -f "$(TOOLCHAIN)/include/orbis/libkernel.h" || { echo "ERROR: $(TOOLCHAIN) bukan root OpenOrbis yang valid."; exit 1; }
	@echo "TOOLCHAIN      = $(TOOLCHAIN)"
	@command -v $(CC) >/dev/null || { echo "ERROR: $(CC) tidak ditemukan."; exit 1; }
	@command -v $(LD) >/dev/null || { echo "ERROR: $(LD) tidak ditemukan (pasang lld)."; exit 1; }
	@test -x "$(TOOLCHAIN)/bin/$(CDIR)/create-fself" || { echo "ERROR: create-fself tidak ada di $(TOOLCHAIN)/bin/$(CDIR)/"; exit 1; }
	@test -x "$(TOOLCHAIN)/bin/$(CDIR)/create-gp4" || { echo "ERROR: create-gp4 tidak ada di $(TOOLCHAIN)/bin/$(CDIR)/"; exit 1; }
	@test -x "$(TOOLCHAIN)/bin/$(CDIR)/PkgTool.Core" || { echo "ERROR: PkgTool.Core tidak ada di $(TOOLCHAIN)/bin/$(CDIR)/"; exit 1; }
	@echo "clang          = $$($(CC) --version | head -1)"
	@echo "ld.lld         = $$(command -v $(LD))"
	@echo "TITLE_ID       = $(TITLE_ID)"
	@echo "CONTENT_ID     = $(CONTENT_ID)"
	@echo "PKGTOOL_MODE   = $(PKGTOOL_MODE) (auto: windows-dotnet bila dotnet.exe ditemukan, selain itu linux)"
	@echo "check-toolchain: OK"

check-deps:
	@test -f "$(ARIA2_PREFIX)/lib/libaria2.a" || { echo "ERROR: libaria2 belum ada. Jalankan: bash scripts/build-aria2.sh all"; exit 1; }
	@test -f "$(SYSROOT)/lib/libssl.a" || { echo "ERROR: sysroot deps belum ada. Jalankan: bash scripts/build-aria2.sh all"; exit 1; }
	@test -f "$(SYSROOT)/lib/libcurl.a" || { echo "ERROR: libcurl.a belum ada. Jalankan: bash scripts/build-aria2.sh curl"; exit 1; }
	@test -f "/etc/ssl/certs/ca-certificates.crt" || { echo "ERROR: CA bundle host tidak ada (pasang ca-certificates)."; exit 1; }
	@test -f "resources/fonts/Gontserrat-Regular.ttf" || { echo "ERROR: font UI tidak ada di resources/fonts/."; exit 1; }

$(OBJ_DIR):
	mkdir -p $(OBJ_DIR)

$(OBJ_DIR)/%.o: source/%.cpp | $(OBJ_DIR)
	mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -o $@ $<

$(OBJ_DIR)/%.o: source/%.c | $(OBJ_DIR)
	mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -o $@ $<

$(BUILD_DIR)/litch.elf: $(OBJS) | check-deps
	mkdir -p $(BUILD_DIR)
	$(LD) $(OBJS) -o $@ $(LDFLAGS)

# create-fself menulis DUA output: .oelf (ELF perantara) dan SELF yang
# namanya diberikan --eboot, di current directory. Yang masuk paket
# adalah SELF tersebut (magic 4f153d1d) — menyalin .oelf mentah ke paket
# membuat kernel menolak exec (ENOEXEC / CE-30008-1).
$(BUILD_DIR)/eboot.bin: $(BUILD_DIR)/litch.elf | $(BUILD_DIR)
	cd $(BUILD_DIR) && $(TOOLCHAIN)/bin/$(CDIR)/create-fself -in=litch.elf -out=litch.oelf --eboot "eboot.bin" --paid 0x3800000000000011

$(STAGE_DIR)/eboot.bin: $(BUILD_DIR)/eboot.bin
	mkdir -p $(STAGE_DIR)
	cp $< $@

$(STAGE_DIR)/sce_sys/param.sfo: toolchain/env.mk
	mkdir -p $(STAGE_DIR)/sce_sys
	$(PKGTOOL_LINUX) sfo_new $@
	$(PKGTOOL_LINUX) sfo_setentry $@ APP_TYPE --type Integer --maxsize 4 --value 1
	$(PKGTOOL_LINUX) sfo_setentry $@ APP_VER --type Utf8 --maxsize 8 --value '$(VERSION)'
	$(PKGTOOL_LINUX) sfo_setentry $@ ATTRIBUTE --type Integer --maxsize 4 --value 0
	$(PKGTOOL_LINUX) sfo_setentry $@ CATEGORY --type Utf8 --maxsize 4 --value 'gd'
	$(PKGTOOL_LINUX) sfo_setentry $@ CONTENT_ID --type Utf8 --maxsize 48 --value '$(CONTENT_ID)'
	$(PKGTOOL_LINUX) sfo_setentry $@ DOWNLOAD_DATA_SIZE --type Integer --maxsize 4 --value 0
	$(PKGTOOL_LINUX) sfo_setentry $@ SYSTEM_VER --type Integer --maxsize 4 --value 0
	$(PKGTOOL_LINUX) sfo_setentry $@ TITLE --type Utf8 --maxsize 128 --value '$(TITLE)'
	$(PKGTOOL_LINUX) sfo_setentry $@ TITLE_ID --type Utf8 --maxsize 12 --value '$(TITLE_ID)'
	$(PKGTOOL_LINUX) sfo_setentry $@ VERSION --type Utf8 --maxsize 8 --value '$(VERSION)'

$(STAGE_DIR)/sce_sys/icon0.png: resources/sce_sys/icon0.png
	mkdir -p $(STAGE_DIR)/sce_sys
	cp $< $@

$(STAGE_DIR)/sce_sys/pic0.png: resources/sce_sys/pic0.png
	mkdir -p $(STAGE_DIR)/sce_sys
	cp $< $@

$(STAGE_DIR)/sce_sys/about/right.sprx: $(SAMPLE_DIR)/sce_sys/about/right.sprx
	mkdir -p $(STAGE_DIR)/sce_sys/about
	cp $< $@

$(STAGE_DIR)/sce_module/libc.prx: $(SAMPLE_DIR)/sce_module/libc.prx
	mkdir -p $(STAGE_DIR)/sce_module
	cp $< $@

$(STAGE_DIR)/sce_module/libSceFios2.prx: $(SAMPLE_DIR)/sce_module/libSceFios2.prx
	mkdir -p $(STAGE_DIR)/sce_module
	cp $< $@

# CA bundle + font UI di assets/ (skeleton rootdir create-gp4 tidak
# mengenal folder data/ baru — temuan Spike S1; packaging final Fase 10).
$(STAGE_DIR)/assets/cacert.pem: /etc/ssl/certs/ca-certificates.crt
	mkdir -p $(STAGE_DIR)/assets
	cp $< $@

$(STAGE_DIR)/assets/fonts/Gontserrat-Regular.ttf: resources/fonts/Gontserrat-Regular.ttf
	mkdir -p $(STAGE_DIR)/assets/fonts
	cp $< $@

$(STAGE_DIR)/pkg.gp4: $(STAGE_DIR)/eboot.bin $(STAGE_DIR)/sce_sys/param.sfo $(STAGE_DIR)/sce_sys/icon0.png $(STAGE_DIR)/sce_sys/pic0.png $(STAGE_DIR)/sce_sys/about/right.sprx $(STAGE_DIR)/sce_module/libc.prx $(STAGE_DIR)/sce_module/libSceFios2.prx $(STAGE_DIR)/assets/cacert.pem $(STAGE_DIR)/assets/fonts/Gontserrat-Regular.ttf
	cd $(STAGE_DIR) && $(TOOLCHAIN)/bin/$(CDIR)/create-gp4 -out pkg.gp4 --content-id=$(CONTENT_ID) --files "eboot.bin sce_sys/about/right.sprx sce_sys/param.sfo sce_sys/icon0.png sce_sys/pic0.png sce_module/libSceFios2.prx sce_module/libc.prx assets/cacert.pem assets/fonts/Gontserrat-Regular.ttf"

# Salinan lokal PkgTool.Core.dll toolchain (hanya dipakai mode windows-dotnet).
pkgtool-bin:
	mkdir -p $(PKGTOOL_DIR)
	cp $(TOOLCHAIN)/bin/windows/PkgTool.Core.dll $(TOOLCHAIN)/bin/windows/PkgTool.Core.runtimeconfig.json $(TOOLCHAIN)/bin/windows/LibOrbisPkg.dll $(TOOLCHAIN)/bin/windows/LibOrbisPkg.Core.dll $(PKGTOOL_DIR)/

$(STAGE_PKG): $(STAGE_DIR)/pkg.gp4 | pkgtool-bin
	@if [ "$(PKGTOOL_MODE)" != "linux" ] && [ -x "/mnt/c/Program Files/dotnet/dotnet.exe" ]; then \
		DLL_WIN=$$(wslpath -w "$$(pwd)/$(PKGTOOL_DIR)/PkgTool.Core.dll"); \
		echo "pkg_build via windows-dotnet: $$DLL_WIN"; \
		cd $(STAGE_DIR) && WSLENV=DOTNET_ROLL_FORWARD DOTNET_ROLL_FORWARD=LatestMajor "/mnt/c/Program Files/dotnet/dotnet.exe" "$$DLL_WIN" pkg_build pkg.gp4 .; \
	elif [ "$(PKGTOOL_MODE)" = "linux" ] || [ "$(PKGTOOL_MODE)" = "auto" ]; then \
		echo "pkg_build via PkgTool.Core linux"; \
		cd $(STAGE_DIR) && DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1 $(TOOLCHAIN)/bin/$(CDIR)/PkgTool.Core pkg_build pkg.gp4 .; \
	else \
		echo "ERROR: PKGTOOL_MODE=$(PKGTOOL_MODE) tidak dikenal (pakai auto/linux/windows-dotnet)."; exit 1; \
	fi
	@test -f $(STAGE_PKG)

$(FINAL_PKG): $(STAGE_PKG)
	cp $< $@
	@echo "Hasil build: $@"
	@ls -lh $@
	@sha256sum $@

clean:
	rm -rf $(BUILD_DIR)
