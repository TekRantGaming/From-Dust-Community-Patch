#!/bin/sh
# Builds FromDust.CommunityPatch-<version>-Automatic-Setup-Linux.AppImage, on Linux (g++, mksquashfs).
#   PAYLOAD  the patch's files (build/payload, from build-installer.sh); font.bin (the installer's text,
#            Noto Sans baked by tools/installer/bake_font.py) is taken from here
#   RUNTIME  the AppImage type 2 runtime (github.com/AppImage/type2-runtime, MIT), the program put in
#            front of the squashfs image that mounts it and runs AppRun
#   OUT      where the AppImage goes (default build/release)
# The installer links against nothing beyond glibc and libstdc++; SDL2 is opened at run time.
set -e
cd "$(dirname "$0")"
: "${PAYLOAD:?set PAYLOAD}" "${RUNTIME:?set RUNTIME}"
V=$(tr -d '\r' < ../../src/version.h | sed -n 's/#define VERSION "\(.*\)"/\1/p')
B=${BUILD:-../../build/linux}
OUT=${OUT:-../../build/release}
rm -rf "$B" && mkdir -p "$B/AppDir/payload" "$OUT"
g++ -std=gnu++17 -O2 -Wall -Wno-unused-result -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -pthread -static-libgcc \
    installer_linux.cpp -o "$B/AppDir/AppRun" -ldl -s
cp "$PAYLOAD"/* "$B/AppDir/payload/"
cp font.bin "$B/AppDir/payload/"
cp fromdust-community-patch.desktop "$B/AppDir/"
cp "$PAYLOAD/../icon.png" "$B/AppDir/fromdust-community-patch.png" 2>/dev/null || cp icon.png "$B/AppDir/fromdust-community-patch.png"
ln -s fromdust-community-patch.png "$B/AppDir/.DirIcon"
mksquashfs "$B/AppDir" "$B/app.squashfs" -root-owned -noappend -comp zstd -quiet
A="$OUT/FromDust.CommunityPatch-$V-Automatic-Setup-Linux.AppImage"
cat "$RUNTIME" "$B/app.squashfs" > "$A"
chmod +x "$A"
echo "built $A"
# The newest glibc and libstdc++ versions it asks for: what the oldest system that runs it must have.
objdump -T "$B/AppDir/AppRun" | grep -o 'GLIBC_[0-9.]*\|GLIBCXX_[0-9.]*\|CXXABI_[0-9.]*' | sort -t_ -k2 -V | awk -F_ '{v[$1]=$0} END {for (k in v) print "needs " v[k]}'
