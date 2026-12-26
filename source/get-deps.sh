#!/bin/sh
# Puts the libraries the build uses into deps/: Dear ImGui (MIT), GamepadMotionHelpers (MIT, gyro aiming), and SDL 3.4.22
# (zlib) with libusb 1.0.30 (LGPL 2.1), which build-sdl.sh downloads and compiles (about a minute).
set -e
cd "$(dirname "$0")"; mkdir -p deps; cd deps
if [ ! -f imgui/imgui.cpp ]; then
  git clone -q https://github.com/ocornut/imgui.git imgui
  git -C imgui checkout -q 045bcaec66267d6bdde62a1c58babdf9fec679a8
fi
if [ ! -f gmh/GamepadMotion.hpp ]; then
  git clone -q https://github.com/JibbSmart/GamepadMotionHelpers.git gmh
  git -C gmh checkout -q f1a76007ec058122a4bb6f19c816c6c0c7b7f12a
fi
[ -f sdl3/lib/libSDL3.a ] || sh ../build-sdl.sh
echo "deps ready"
