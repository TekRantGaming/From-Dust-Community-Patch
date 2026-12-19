#!/bin/sh
# Builds the release: build/release/FromDust.CommunityPatch-<version>-Automatic-Setup-Windows.exe (the installer, with the
# patch inside) and build/release/FromDust.CommunityPatch-<version>-Manual-Installation-Windows-Linux.zip (the same files, to copy by hand).
# Run build-clang.sh first. CLANG_BIN as for build-clang.sh. HUD_BIN: the HUD button atlas made by
# tools/prompts/gen_hud.py from the game's files (default: ../work/prompts/out/).
set -e
cd "$(dirname "$0")"
B=${CLANG_BIN:+$CLANG_BIN/}
V=$(tr -d '\r' < src/version.h | sed -n 's/#define VERSION "\(.*\)"/\1/p')
HUD_BIN=${HUD_BIN:-../work/prompts/out/FromDust.CommunityPatch.prompts-hud.bin}
[ -f build/dinput8.dll ] || { echo "run build-clang.sh first"; exit 1; }
[ -f "$HUD_BIN" ] || { echo "HUD_BIN not found: $HUD_BIN"; exit 1; }

P=build/payload
rm -rf "$P" && mkdir -p "$P" build/release
cp build/dinput8.dll FromDust.CommunityPatch.ini data/FromDust.CommunityPatch.esrgan.bin prompts/*.dds "$HUD_BIN" "$P/"
cp LICENSE "$P/FromDust.CommunityPatch.license.txt"
cp THIRD-PARTY-NOTICES.txt "$P/FromDust.CommunityPatch.third-party.txt"

abs() { (cd "$(dirname "$1")" && echo "$(pwd -W 2>/dev/null || pwd)/$(basename "$1")"); }
{
    for f in "IDR_DLL dinput8.dll" "IDR_INI FromDust.CommunityPatch.ini" "IDR_MODEL FromDust.CommunityPatch.esrgan.bin" \
             "IDR_XBOX FromDust.CommunityPatch.prompts-xbox.dds" "IDR_PS FromDust.CommunityPatch.prompts-playstation.dds" \
             "IDR_HUD FromDust.CommunityPatch.prompts-hud.bin" "IDR_LICENSE FromDust.CommunityPatch.license.txt" \
             "IDR_THIRD FromDust.CommunityPatch.third-party.txt"; do
        set -- $f
        echo "$1 RCDATA \"$(abs "$P/$2")\""
    done
} > build/payload.rc

"${B}i686-w64-mingw32-windres" -I build -I installer installer/installer.rc -O coff -o build/installer_res.o
"${B}i686-w64-mingw32-clang++" -std=c++17 -O2 -municode -mwindows -static -static-libgcc -static-libstdc++ \
    -Wno-missing-braces -Wno-unused-function \
    installer/installer.cpp build/installer_res.o -o "build/release/FromDust.CommunityPatch-$V-Automatic-Setup-Windows.exe" \
    -luser32 -lgdi32 -lshell32 -lole32 -ladvapi32 -lversion -limagehlp -lwinhttp
echo "built build/release/FromDust.CommunityPatch-$V-Automatic-Setup-Windows.exe"

# the zip: the instructions, and the files in a folder to drag into the game's folder
Z=build/zip
rm -rf "$Z" && mkdir -p "$Z/Game files"
cp "$P"/* "$Z/Game files/"
cp installer/HOW-TO-INSTALL.txt "$Z/HOW TO INSTALL.txt"
# Python's zipfile writes "/" between folders. PowerShell's Compress-Archive writes "\\", which Linux and macOS
# tools take as part of the file name (every file came out as "Game files\\dinput8.dll").
"${PYTHON:-python}" -I tools/installer/make_zip.py "$Z" "build/release/FromDust.CommunityPatch-$V-Manual-Installation-Windows-Linux.zip"
echo "built build/release/FromDust.CommunityPatch-$V-Manual-Installation-Windows-Linux.zip"
