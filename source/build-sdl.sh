#!/bin/sh
# Builds deps/sdl3: SDL 3.4.22 as a static 32-bit Windows library with only its controller and motion sensor parts, and libusb 1.0.30,
# which SDL uses for the controllers that need more than a HID connection (Switch 2 pads, GameCube adapters).
# SDL's ready-made MinGW package has no static library, so it is built here, with the same compiler as the mod.
# Called by get-deps.sh. Needs CMake, Ninja and Zig ("pip install ziglang cmake ninja").
set -e
cd "$(dirname "$0")"; mkdir -p deps; cd deps; D=$(pwd)
fetch() {       # folder, address, tag, commit
  [ -d "$1/.git" ] || git -c advice.detachedHead=false clone -q --depth 1 --branch "$3" "$2" "$1"
  [ "$(git -C "$1" rev-parse HEAD)" = "$4" ] || { echo "$1 is not $3 ($4)"; exit 1; }
}
fetch SDL-3.4.22 https://github.com/libsdl-org/SDL.git release-3.4.22 4efb4a0d95e8187a77f2574d197e6843e483c5bf
fetch libusb-1.0.30 https://github.com/libusb/libusb.git v1.0.30 87a55632db62c9bdc58cd31d3ccfa673f1bb017f
B=$D/build-sdl3; rm -rf "$B" sdl3; mkdir -p "$B/bin" "$B/usb" sdl3/include sdl3/lib
for t in cc ar ranlib rc; do printf '#!/bin/sh\nexec python3 -m ziglang %s "$@"\n' "$t" > "$B/bin/zig$t"; done
printf '#!/bin/sh\nexec python3 -m ziglang cc -target x86-windows-gnu "$@"\n' > "$B/bin/zigcc"
printf '#!/bin/sh\nexec python3 -m ziglang c++ -target x86-windows-gnu "$@"\n' > "$B/bin/zigcxx"; chmod +x "$B"/bin/*

# libusb: the Windows backend only
cat > "$B/usb/config.h" <<'EOF'
#define DEFAULT_VISIBILITY
#define ENABLE_LOGGING 1
#define PLATFORM_WINDOWS 1
#define PRINTF_FORMAT(a, b) __attribute__((__format__(__printf__, a, b)))
#define _GNU_SOURCE 1
EOF
L=$D/libusb-1.0.30/libusb
for f in core descriptor hotplug io strerror sync os/events_windows os/threads_windows os/windows_common os/windows_usbdk os/windows_winusb; do
  "$B/bin/zigcc" -c -O2 -mstackrealign -fno-sanitize=undefined -w -D_WIN32_WINNT=0x0601 -I"$B/usb" -I"$L" -I"$L/os" "$L/$f.c" -o "$B/usb/$(basename $f).o"
done
"$B/bin/zigar" rcs sdl3/lib/libusb-1.0.a "$B"/usb/*.o; mkdir -p "$B/usbinc"; cp "$L/libusb.h" "$B/usbinc/"

cat > "$B/toolchain.cmake" <<EOF
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86)
set(CMAKE_C_COMPILER "$B/bin/zigcc")
set(CMAKE_CXX_COMPILER "$B/bin/zigcxx")
set(CMAKE_RC_COMPILER "$B/bin/zigrc")
set(CMAKE_AR "$B/bin/zigar" CACHE FILEPATH "")
set(CMAKE_RANLIB "$B/bin/zigranlib" CACHE FILEPATH "")
EOF
cmake -S "$D/SDL-3.4.22" -B "$B/sdl" -G Ninja -DCMAKE_TOOLCHAIN_FILE="$B/toolchain.cmake" -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_C_FLAGS="-mstackrealign -fno-sanitize=undefined" -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TEST_LIBRARY=OFF -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF -DSDL_INSTALL=OFF \
  -DSDL_AUDIO=ON -DSDL_WASAPI=OFF -DSDL_DISKAUDIO=OFF -DSDL_DUMMYAUDIO=OFF -DSDL_VIDEO=OFF -DSDL_RENDER=OFF -DSDL_GPU=OFF -DSDL_CAMERA=OFF -DSDL_HAPTIC=OFF -DSDL_SENSOR=ON -DSDL_POWER=OFF -DSDL_DIALOG=OFF -DSDL_TRAY=OFF \
  -DSDL_JOYSTICK=ON -DSDL_HIDAPI=ON -DSDL_HIDAPI_JOYSTICK=ON -DSDL_VIRTUAL_JOYSTICK=ON -DSDL_HIDAPI_LIBUSB=ON -DSDL_HIDAPI_LIBUSB_SHARED=OFF \
  -DLibUSB_LIBRARY="$D/sdl3/lib/libusb-1.0.a" -DLibUSB_INCLUDE_PATH="$B/usbinc" > "$B/cmake.log" 2>&1 || { tail -40 "$B/cmake.log"; exit 1; }
ninja -C "$B/sdl" SDL3-static > "$B/ninja.log" 2>&1 || { tail -40 "$B/ninja.log"; exit 1; }
cp "$(find "$B/sdl" -maxdepth 1 -name 'libSDL3*.a' -o -maxdepth 1 -name 'SDL3-static.lib' | head -1)" sdl3/lib/libSDL3.a
cp -r "$D/SDL-3.4.22/include/SDL3" sdl3/include/
echo "SDL 3.4.22 ready in deps/sdl3"
