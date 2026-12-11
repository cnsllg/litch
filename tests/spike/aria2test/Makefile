# Litch Spike S1 — libaria2 test app (separate from the main app).
#
# Prerequisite: bash scripts/build-aria2.sh (from the repo root) has built
# ~/litch-build/{sysroot,aria2}. Then:  make clean && make
# Result: build/Litch-aria2-spike.pkg
#
# Title-ID deliberately differs from the main app (PKGD00001) so the spike
# can be installed side by side with the Phase 0 Litch on the console.

include ../../../toolchain/env.mk

TITLE       := Litch Aria2 Spike
TITLE_ID    := PKGD00002
CONTENT_ID  := IV0000-PKGD00002_00-LITCHSPIKE000000

UNAME_S := $(shell uname -s)
TOOLCHAIN := $(OO_PS4_TOOLCHAIN)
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
FINAL_PKG   := $(BUILD_DIR)/Litch-aria2-spike.pkg
STAGE_PKG   := $(STAGE_DIR)/$(CONTENT_ID).pkg
RESOURCES   := ../../../resources

SRCS_CPP := $(wildcard *.cpp)
OBJS     := $(patsubst %.cpp,$(OBJ_DIR)/%.o,$(SRCS_CPP))

CFLAGS   := --target=x86_64-pc-freebsd12-elf -fPIC -funwind-tables -O2 -c -isysroot $(TOOLCHAIN) -isystem $(TOOLCHAIN)/include -isystem $(SYSROOT)/include -isystem $(ARIA2_PREFIX)/include
CXXFLAGS := $(CFLAGS) -D_GNU_SOURCE -D__PS4__ -D__OPENORBIS__ -D__ORBIS__ -std=c++17 -pthread -isystem $(TOOLCHAIN)/include/c++/v1
LDFLAGS  := -m elf_x86_64 -pie --script $(TOOLCHAIN)/link.x --eh-frame-hdr -L$(SYSROOT)/lib -L$(ARIA2_PREFIX)/lib -L$(TOOLCHAIN)/lib \
	--start-group $(ARIA2_PREFIX)/lib/libaria2.a $(SYSROOT)/lib/libssl.a $(SYSROOT)/lib/libcrypto.a $(SYSROOT)/lib/libz.a $(SYSROOT)/lib/libexpat.a --end-group \
	$(LIBS) -lSceNet -lSceNetCtl -lSceSysmodule -lpthread $(TOOLCHAIN)/lib/crt1.o

PKGTOOL_LINUX := DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1 $(TOOLCHAIN)/bin/$(CDIR)/PkgTool.Core

.PHONY: all clean check-deps pkgtool-bin
all: $(FINAL_PKG)

check-deps:
	@test -f "$(ARIA2_PREFIX)/lib/libaria2.a" || { echo "ERROR: libaria2 not found. Run from the repo root: bash scripts/build-aria2.sh all"; exit 1; }
	@test -f "$(SYSROOT)/lib/libssl.a" || { echo "ERROR: sysroot deps not found (libssl.a). Run bash scripts/build-aria2.sh all"; exit 1; }
	@test -f "/etc/ssl/certs/ca-certificates.crt" || { echo "ERROR: host CA bundle not found (install the ca-certificates package)."; exit 1; }
	@echo "check-deps: OK (aria2=$(ARIA2_PREFIX))"

$(OBJ_DIR):
	mkdir -p $(OBJ_DIR)

$(OBJ_DIR)/%.o: %.cpp | $(OBJ_DIR) check-deps
	$(CXX) $(CXXFLAGS) -o $@ $<

$(BUILD_DIR)/spike.elf: $(OBJS)
	mkdir -p $(BUILD_DIR)
	$(LD) $(OBJS) -o $@ $(LDFLAGS)

# The real SELF is written by create-fself as eboot.bin in the cwd (build/) —
# jangan kemas .oelf mentahnya (ENOEXEC CE-30008-1, lihat Phase 0).
$(BUILD_DIR)/eboot.bin: $(BUILD_DIR)/spike.elf | $(BUILD_DIR)
	cd $(BUILD_DIR) && $(TOOLCHAIN)/bin/$(CDIR)/create-fself -in=spike.elf -out=spike.oelf --eboot "eboot.bin" --paid 0x3800000000000011

$(STAGE_DIR)/eboot.bin: $(BUILD_DIR)/eboot.bin
	mkdir -p $(STAGE_DIR)
	cp $< $@

$(STAGE_DIR)/sce_sys/param.sfo: ../../../toolchain/env.mk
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

$(STAGE_DIR)/sce_sys/icon0.png: $(RESOURCES)/sce_sys/icon0.png
	mkdir -p $(STAGE_DIR)/sce_sys
	cp $< $@

$(STAGE_DIR)/sce_sys/pic0.png: $(RESOURCES)/sce_sys/pic0.png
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

# CA bundle under assets/: the create-gp4 rootdir skeleton has no new
# data/ folder (PkgTool BuildFSTree fails). The Phase 2 main app will
# memakai /app0/data/cacert.pem lewat packaging-nya sendiri.
$(STAGE_DIR)/assets/cacert.pem: /etc/ssl/certs/ca-certificates.crt
	mkdir -p $(STAGE_DIR)/assets
	cp $< $@

$(STAGE_DIR)/pkg.gp4: $(STAGE_DIR)/eboot.bin $(STAGE_DIR)/sce_sys/param.sfo $(STAGE_DIR)/sce_sys/icon0.png $(STAGE_DIR)/sce_sys/pic0.png $(STAGE_DIR)/sce_sys/about/right.sprx $(STAGE_DIR)/sce_module/libc.prx $(STAGE_DIR)/sce_module/libSceFios2.prx $(STAGE_DIR)/assets/cacert.pem
	cd $(STAGE_DIR) && $(TOOLCHAIN)/bin/$(CDIR)/create-gp4 -out pkg.gp4 --content-id=$(CONTENT_ID) --files "eboot.bin sce_sys/about/right.sprx sce_sys/param.sfo sce_sys/icon0.png sce_sys/pic0.png sce_module/libSceFios2.prx sce_module/libc.prx assets/cacert.pem"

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
