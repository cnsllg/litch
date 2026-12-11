# CMake toolchain file untuk dependensi C/C++ Litch Spike S1 (OpenOrbis stok).
# Dipakai: -DCMAKE_TOOLCHAIN_FILE=toolchain/ps4-cross.cmake
#          -DPS4_SYSROOT=$HOME/litch-build/sysroot -DOPENORBIS_PATH=$HOME/Code/ps4-toolchain
#
# TRY_COMPILE=STATIC_LIBRARY wajib: binary PS4 tidak bisa dijalankan host,
# jadi check compiler/feature tidak boleh mencoba run hasil compile.

if(NOT DEFINED PS4_SYSROOT)
    set(PS4_SYSROOT "$ENV{HOME}/litch-build/sysroot")
endif()
if(NOT DEFINED OPENORBIS_PATH)
    set(OPENORBIS_PATH "$ENV{HOME}/Code/ps4-toolchain")
endif()

set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
# Bila PS4_CC_WRAPPER/PS4_CXX_WRAPPER diberikan (mis. curl yang menjalankan
# feature-check sebagai link executable), pakai wrapper ps4-cc/ps4-c++ yang
# sudah menangani link PS4 (crt1.o + link.x + libs) dengan benar.
if(DEFINED PS4_CC_WRAPPER)
    set(CMAKE_C_COMPILER "${PS4_CC_WRAPPER}")
else()
    set(CMAKE_C_COMPILER clang)
endif()
if(DEFINED PS4_CXX_WRAPPER)
    set(CMAKE_CXX_COMPILER "${PS4_CXX_WRAPPER}")
else()
    set(CMAKE_CXX_COMPILER clang++)
endif()
set(CMAKE_C_COMPILER_AR llvm-ar-18)
set(CMAKE_CXX_COMPILER_AR llvm-ar-18)
set(CMAKE_C_COMPILER_RANLIB llvm-ranlib-18)
set(CMAKE_CXX_COMPILER_RANLIB llvm-ranlib-18)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

set(_PS4_FLAGS
    --target=x86_64-pc-freebsd12-elf
    -D_GNU_SOURCE -D__PS4__ -D__OPENORBIS__ -D__ORBIS__ -DPS4
    -D__BSD_VISIBLE -D_BSD_SOURCE
    -fPIC -funwind-tables -march=btver2
    -isysroot ${OPENORBIS_PATH} -nostdlibinc
    -DSOL_IP=0
    -isystem ${PS4_SYSROOT}/include -isystem ${OPENORBIS_PATH}/include)
# Kode C dibangun sebagai Unix generik (tanpa __FreeBSD__) seperti pola Wisp:
# jalur FreeBSD libc++ headers tidak dipakai; ini menghindari panggilan
# libc FreeBSD yang tidak ada di headers musl OpenOrbis.
# FLAGS_INIT harus string space-separated, bukan list CMake (semicolon
# akan lolos ke shell sebagai pemisah perintah).
string(JOIN " " _PS4_FLAGS_STR ${_PS4_FLAGS})
set(CMAKE_C_FLAGS_INIT "${_PS4_FLAGS_STR} -U__FreeBSD__")
set(CMAKE_CXX_FLAGS_INIT "-nostdinc++ -isystem ${OPENORBIS_PATH}/include/c++/v1 ${_PS4_FLAGS_STR}")

set(CMAKE_FIND_ROOT_PATH ${PS4_SYSROOT} ${OPENORBIS_PATH})
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY BOTH)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE BOTH)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE BOTH)
