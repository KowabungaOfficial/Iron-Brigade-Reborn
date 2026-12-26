#!/bin/sh
# Builds out/dinput8.dll. Needs Python 3 with "pip install ziglang" (Zig 0.17 compiles for 32-bit Windows from any OS)
# and the two libraries that get-deps.sh downloads into deps/ (or point IMGUI and SDL elsewhere).
set -e
cd "$(dirname "$0")"; HERE=$(pwd)
IMGUI=${IMGUI:-$HERE/deps/imgui}; SDL=${SDL:-$HERE/deps/SDL2-2.32.10/i686-w64-mingw32}
[ -f "$IMGUI/imgui.cpp" ] && [ -f "$SDL/lib/libSDL2.a" ] || { echo "Run ./get-deps.sh first"; exit 1; }
cd src; mkdir -p ../out
python3 -m ziglang c++ -target x86-windows-gnu -shared -O2 -s -std=c++17 -masm=intel -mstackrealign -fno-exceptions -fno-rtti \
  -I"$IMGUI" -I"$IMGUI/backends" -I"$SDL/include/SDL2" -DSDL_MAIN_HANDLED -DIMGUI_DISABLE_DEMO_WINDOWS -DIMGUI_DISABLE_WIN32_DEFAULT_IME_FUNCTIONS \
  main.cpp patches.cpp overlay.cpp taa.cpp smooth.cpp wide.cpp menu.cpp pad.cpp icons.cpp display.cpp split.cpp splitnet.cpp splitview.cpp splitinput.cpp online.cpp renderer.cpp sound.cpp update.cpp "$IMGUI"/imgui.cpp "$IMGUI"/imgui_draw.cpp "$IMGUI"/imgui_tables.cpp "$IMGUI"/imgui_widgets.cpp "$IMGUI"/backends/imgui_impl_dx9.cpp \
  dinput8.def -luser32 -lgdi32 "$SDL/lib/libSDL2.a" -lsetupapi -lwinmm -limm32 -lversion -loleaut32 -lole32 -lgdi32 -luser32 -lcfgmgr32 -luuid -ladvapi32 -lshell32 -lws2_32 -liphlpapi $EXTRA -o "${OUT:-../out/dinput8.dll}"
