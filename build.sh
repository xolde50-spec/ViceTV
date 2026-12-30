#!/bin/sh
# Compile ViceTV.asi et vicetv-js.exe avec zig (pip install ziglang).
# SDK : le dossier "SDK" de la version 0.29.2 de ViceHook (https://github.com/0x000NULL/vicehook/releases)
#   SDK=/chemin/vers/SDK ./build.sh
# vicetv-js.exe demande aussi QJS (sources de quickjs-ng 0.18.0) et MIMALLOC (sources de mimalloc 2.2.4)
set -e
: "${SDK:?indique le dossier SDK de ViceHook : SDK=/chemin/vers/SDK ./build.sh}"
cd "$(dirname "$0")/src"
python3 -m ziglang c++ -target x86_64-windows-gnu -std=c++17 -O2 -s -shared -DUNICODE -D_UNICODE -Wall -Wno-unused-function -I"$SDK/inc" \
  ver.rc main.cpp player.cpp screen.cpp net.cpp phone.cpp web.cpp canvas.cpp tvwatch.cpp tvscreen.cpp lang.cpp late.cpp "$SDK/lib/ViceHook.lib" \
  -lwinmm -lwinhttp -lole32 -luuid -lgdi32 -lwindowscodecs -lshell32 -o ../ViceTV.asi
echo "ViceTV.asi est prêt"
[ -n "$QJS" ] && [ -n "$MIMALLOC" ] || { echo "vicetv-js.exe : indique aussi QJS et MIMALLOC pour le compiler"; exit 0; }
Z="python3 -m ziglang"; O=$(mktemp -d)
T="-target x86_64-windows-gnu -O3 -DNDEBUG -D_GNU_SOURCE -DWIN32_LEAN_AND_MEAN -D_WIN32_WINNT=0x0A00 -w -I$QJS -I$MIMALLOC/include"
for f in quickjs libregexp libunicode dtoa; do $Z cc $T -c "$QJS/$f.c" -o "$O/$f.o"; done
$Z cc $T -c "$MIMALLOC/src/static.c" -o "$O/mi.o"
$Z c++ $T -std=c++17 -s -municode -DUNICODE -D_UNICODE outil/js.cpp "$O"/*.o -lpsapi -lshell32 -luser32 -ladvapi32 -lbcrypt -o ../vicetv-js.exe
rm -r "$O"
echo "vicetv-js.exe est prêt"
