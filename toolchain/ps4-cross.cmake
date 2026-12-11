# CMake toolchain file for Litch Spike S1 C/C++ dependencies (stock OpenOrbis).
# Dipakai: -DCMAKE_TOOLCHAIN_FILE=toolchain/ps4-cross.cmake
#          -DPS4_SYSROOT=$HOME/litch-build/sysroot -DOPENORBIS_PATH=$HOME/Code/ps4-toolchain
#
# TRY_COMPILE=STATIC_LIBRARY is required: PS4 binaries cannot run on the host,
# so compiler/feature checks must not try to run what they compile.

if(NOT DEFINED PS4_SYSROOT)
    set(PS4_SYSROOT "$ENV{HOME}/litch-build/sysroot")
endif()
if(NOT DEFINED OPENORBIS_PATH)
    set(OPENORBIS_PATH "$ENV{HOME}/Code/ps4-toolchain")
endif()

set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
# When PS4_CC_WRAPPER/PS4_CXX_WRAPPER are given (e.g. curl, which runs
# feature checks as executable links), use the ps4-cc/ps4-c++ wrappers that
# already handle PS4 linking (crt1.o + link.x + libs) correctly.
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
# C code is built as generic Unix (without __FreeBSD__), following the Wisp pattern:
# FreeBSD libc++ header paths are not used; this avoids calls
# to FreeBSD libc functions missing from the OpenOrbis musl headers.
# FLAGS_INIT must be a space-separated string, not a CMake list (semicolons
# would leak into the shell as command separators).
string(JOIN " " _PS4_FLAGS_STR ${_PS4_FLAGS})
set(CMAKE_C_FLAGS_INIT "${_PS4_FLAGS_STR} -U__FreeBSD__")
set(CMAKE_CXX_FLAGS_INIT "-nostdinc++ -isystem ${OPENORBIS_PATH}/include/c++/v1 ${_PS4_FLAGS_STR}")

set(CMAKE_FIND_ROOT_PATH ${PS4_SYSROOT} ${OPENORBIS_PATH})
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY BOTH)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE BOTH)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE BOTH)
