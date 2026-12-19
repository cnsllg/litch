# Litch — main app build (Phase 2+, OpenOrbis on WSL2/Linux)
#
# Usage (from WSL):  bash scripts/build-aria2.sh all   (once, for deps)
#                         make check-toolchain && make clean && make
# Result: build/Litch.pkg (+ printed SHA-256).
#
# .pkg creation: Linux PkgTool.Core fails on Ubuntu 24.04 ("No usable
# version of libssl") because its old .NET runtime does not support
# OpenSSL 3. The default `auto` mode therefore uses PkgTool.Core.dll
# (toolchain bin/windows) via Windows dotnet.exe with
# DOTNET_ROLL_FORWARD=LatestMajor when found in /mnt/c. Pure-Linux hosts
# can use PKGTOOL_MODE=linux. See toolchain/env.mk.

include toolchain/env.mk

UNAME_S := $(shell uname -s)
TOOLCHAIN := $(OO_PS4_TOOLCHAIN)
# create-fself reads this env var directly (not a make variable).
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

CFLAGS   := --target=x86_64-pc-freebsd12-elf -fPIC -funwind-tables -O2 -c -MMD -MP -D_GNU_SOURCE -D__PS4__ -D__OPENORBIS__ -D__ORBIS__ -DLITCH_VERSION='"$(VERSION)"' -DLITCH_UPDATE_REPO='"$(UPDATE_REPO)"' -DLITCH_TITLE_ID='"$(TITLE_ID)"' -isysroot $(TOOLCHAIN) -isystem $(TOOLCHAIN)/include -isystem $(SYSROOT)/include -isystem $(ARIA2_PREFIX)/include -I source -I source/third_party/cJSON
CXXFLAGS := $(CFLAGS) -std=c++17 -pthread -isystem $(TOOLCHAIN)/include/c++/v1
LDFLAGS  := -m elf_x86_64 -pie --script $(TOOLCHAIN)/link.x --eh-frame-hdr -L$(SYSROOT)/lib -L$(ARIA2_PREFIX)/lib -L$(TOOLCHAIN)/lib \
	--start-group $(ARIA2_PREFIX)/lib/libaria2.a $(SYSROOT)/lib/libcurl.a $(SYSROOT)/lib/libssl.a $(SYSROOT)/lib/libcrypto.a $(SYSROOT)/lib/libz.a $(SYSROOT)/lib/libexpat.a --end-group \
	$(LIBS) -lSceNet -lSceNetCtl -lSceSysmodule -lSceFreeType -lSceImeDialog -lSceAppInstUtil -lSceBgft -lpthread $(TOOLCHAIN)/lib/crt1.o

# Linux PkgTool.Core is only used for sfo_* (no crypto); invariant
# mode is required because ICU is missing on some distros.
PKGTOOL_LINUX := DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1 $(TOOLCHAIN)/bin/$(CDIR)/PkgTool.Core

.PHONY: all clean check-toolchain check-deps pkgtool-bin
all: $(FINAL_PKG)

check-toolchain:
	@test -n "$(TOOLCHAIN)" || { echo "ERROR: OO_PS4_TOOLCHAIN is not set and the ~/Code/ps4-toolchain fallback was not found. Export it first: export OO_PS4_TOOLCHAIN=$$HOME/Code/ps4-toolchain"; exit 1; }
	@test -f "$(TOOLCHAIN)/include/orbis/libkernel.h" || { echo "ERROR: $(TOOLCHAIN) is not a valid OpenOrbis root."; exit 1; }
	@echo "TOOLCHAIN      = $(TOOLCHAIN)"
	@command -v $(CC) >/dev/null || { echo "ERROR: $(CC) not found."; exit 1; }
	@command -v $(LD) >/dev/null || { echo "ERROR: $(LD) not found (install lld)."; exit 1; }
	@test -x "$(TOOLCHAIN)/bin/$(CDIR)/create-fself" || { echo "ERROR: create-fself missing in $(TOOLCHAIN)/bin/$(CDIR)/"; exit 1; }
	@test -x "$(TOOLCHAIN)/bin/$(CDIR)/create-gp4" || { echo "ERROR: create-gp4 missing in $(TOOLCHAIN)/bin/$(CDIR)/"; exit 1; }
	@test -x "$(TOOLCHAIN)/bin/$(CDIR)/PkgTool.Core" || { echo "ERROR: PkgTool.Core missing in $(TOOLCHAIN)/bin/$(CDIR)/"; exit 1; }
	@echo "clang          = $$($(CC) --version | head -1)"
	@echo "ld.lld         = $$(command -v $(LD))"
	@echo "TITLE_ID       = $(TITLE_ID)"
	@echo "CONTENT_ID     = $(CONTENT_ID)"
	@echo "PKGTOOL_MODE   = $(PKGTOOL_MODE) (auto: windows-dotnet when dotnet.exe is found, otherwise linux)"
	@echo "check-toolchain: OK"

check-deps:
	@test -f "$(ARIA2_PREFIX)/lib/libaria2.a" || { echo "ERROR: libaria2 not found. Run: bash scripts/build-aria2.sh all"; exit 1; }
	@test -f "$(SYSROOT)/lib/libssl.a" || { echo "ERROR: sysroot deps not found. Run: bash scripts/build-aria2.sh all"; exit 1; }
	@test -f "$(SYSROOT)/lib/libcurl.a" || { echo "ERROR: libcurl.a not found. Run: bash scripts/build-aria2.sh curl"; exit 1; }
	@test -f "/etc/ssl/certs/ca-certificates.crt" || { echo "ERROR: host CA bundle not found (install ca-certificates)."; exit 1; }
	@test -f "resources/fonts/Gontserrat-Regular.ttf" || { echo "ERROR: UI font not found in resources/fonts/."; exit 1; }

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

# create-fself writes TWO outputs: .oelf (intermediate ELF) and the SELF
# given via --eboot, in the current directory. What goes into the package
# is that SELF (magic 4f153d1d) — copying the raw .oelf into the package
# makes the kernel reject exec (ENOEXEC / CE-30008-1).
$(BUILD_DIR)/eboot.bin: $(BUILD_DIR)/litch.elf | $(BUILD_DIR)
	cd $(BUILD_DIR) && $(TOOLCHAIN)/bin/$(CDIR)/create-fself -in=litch.elf -out=litch.oelf --eboot "eboot.bin" --paid $(PROCESS_AUTH_ID)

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

# CA bundle + UI font under assets/ (the create-gp4 rootdir skeleton has no
# new data/ folder — Spike S1 finding; final packaging in Phase 10).
$(STAGE_DIR)/assets/cacert.pem: /etc/ssl/certs/ca-certificates.crt
	mkdir -p $(STAGE_DIR)/assets
	cp $< $@

$(STAGE_DIR)/assets/fonts/Gontserrat-Regular.ttf: resources/fonts/Gontserrat-Regular.ttf
	mkdir -p $(STAGE_DIR)/assets/fonts
	cp $< $@

$(STAGE_DIR)/pkg.gp4: $(STAGE_DIR)/eboot.bin $(STAGE_DIR)/sce_sys/param.sfo $(STAGE_DIR)/sce_sys/icon0.png $(STAGE_DIR)/sce_sys/pic0.png $(STAGE_DIR)/sce_sys/about/right.sprx $(STAGE_DIR)/sce_module/libc.prx $(STAGE_DIR)/sce_module/libSceFios2.prx $(STAGE_DIR)/assets/cacert.pem $(STAGE_DIR)/assets/fonts/Gontserrat-Regular.ttf
	cd $(STAGE_DIR) && $(TOOLCHAIN)/bin/$(CDIR)/create-gp4 -out pkg.gp4 --content-id=$(CONTENT_ID) --files "eboot.bin sce_sys/about/right.sprx sce_sys/param.sfo sce_sys/icon0.png sce_sys/pic0.png sce_module/libSceFios2.prx sce_module/libc.prx assets/cacert.pem assets/fonts/Gontserrat-Regular.ttf"

# Local copy of the toolchain PkgTool.Core.dll (windows-dotnet mode only).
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
		echo "ERROR: PKGTOOL_MODE=$(PKGTOOL_MODE) unknown (use auto/linux/windows-dotnet)."; exit 1; \
	fi
	@test -f $(STAGE_PKG)

$(FINAL_PKG): $(STAGE_PKG)
	cp $< $@
	@echo "Build result: $@"
	@ls -lh $@
	@sha256sum $@

clean:
	rm -rf $(BUILD_DIR)

# Generated header dependencies (-MMD -MP). Without these, editing a
# header does not rebuild dependent objects, silently mixing stale and
# fresh translation units (ABI layout mismatch -> CE-34878-0 in Phase 6).
-include $(OBJS:.o=.d)
