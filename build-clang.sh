#!/bin/sh
# Builds build/dinput8.dll with clang for 32-bit MinGW (llvm-mingw), without Visual Studio.
# CLANG_BIN can point to the toolchain's bin folder; otherwise i686-w64-mingw32-clang++ must be on PATH.
set -e
cd "$(dirname "$0")"
B=${CLANG_BIN:+$CLANG_BIN/}
mkdir -p build
"${B}i686-w64-mingw32-windres" src/version.rc -O coff -o build/version.o
"${B}i686-w64-mingw32-clang++" -std=c++17 -O2 -march=pentium4 -msse2 -mfpmath=sse \
    -fms-extensions -fasm-blocks -fdeclspec -fno-strict-aliasing \
    -Wno-microsoft-cast -Wno-unused-variable -Wno-unused-function -Wno-language-extension-token \
    -Wno-ignored-attributes -Wno-unknown-pragmas -Wno-missing-braces \
    -shared -static -static-libgcc -static-libstdc++ \
    src/*.cpp build/version.o src/dinput8.def -o build/dinput8.dll \
    -Wl,--enable-stdcall-fixup -luser32 -lgdi32 -lhid -lsetupapi -lwinhttp -lole32 -lshell32 -ladvapi32 -lwinmm
echo "built build/dinput8.dll"
