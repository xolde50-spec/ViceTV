#!/bin/sh
# Compile ViceTV.asi avec zig (pip install ziglang).
# SDK : le dossier "SDK" de la version 0.29.2 de ViceHook (https://github.com/0x000NULL/vicehook/releases)
#   SDK=/chemin/vers/SDK ./build.sh
set -e
: "${SDK:?indique le dossier SDK de ViceHook : SDK=/chemin/vers/SDK ./build.sh}"
cd "$(dirname "$0")/src"
python3 -m ziglang c++ -target x86_64-windows-gnu -std=c++17 -O2 -s -shared -DUNICODE -D_UNICODE -Wall -Wno-unused-function -I"$SDK/inc" \
  ver.rc main.cpp player.cpp screen.cpp net.cpp phone.cpp canvas.cpp tvwatch.cpp tvscreen.cpp "$SDK/lib/ViceHook.lib" \
  -lwinmm -lwinhttp -lole32 -luuid -lgdi32 -lwindowscodecs -o ../ViceTV.asi
echo "ViceTV.asi est prêt"
