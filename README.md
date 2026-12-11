# Iron Brigade Reborn

Iron Brigade is back at full speed. Now with a true 120 fps (up to 240), 4K, a FOV slider up to 120, more graphics options inside the game's own menus, working draw distance and detail sliders, and support for almost every controller with matching button icons. The game from 2011 plays like new.

<!-- Screenshots: put your pictures in an images folder as screenshot(1).png to screenshot(4).png, then delete this line and the two arrows below.
<h2 align="center">Screenshots</h2>
<p align="center">
  <img src="images/screenshot(1).png" width="49%">
  <img src="images/screenshot(2).png" width="49%">
  <img src="images/screenshot(3).png" width="49%">
  <img src="images/screenshot(4).png" width="49%">
</p>
-->

> [!WARNING]
> Claude Opus 5.5 was used to do a lot of this work.
>
> I just provide files and give it the vision.

Iron Brigade Reborn is one file, `dinput8.dll`, that sits next to the game. It runs the
whole game at a higher rate (not just the camera: physics, weapons, enemies and timers
keep their original speed), adds a full page of graphics options to the game's own
Settings menu, and reads Xbox, PlayStation, Switch and most other controllers. No game
file is changed, and it works offline.


Installation
-------

1. Download `Iron-Brigade-Reborn-3.2.zip` from the [Releases](../../releases) page
   (or `dinput8.dll` from this page).
2. Copy `dinput8.dll` into the folder that contains `IronBrigade.exe`.
3. Start the game. In Display Settings, pick your resolution with the highest Hz listed.

To uninstall, delete `dinput8.dll` (and `IronBrigadeReborn.ini` / `IronBrigadeReborn.log`).

Updating from Graphics+ (the mod's old name): replace the DLL. Your settings carry over.


Features
-------

- **High frame rate:** 30, 60, 90, 120 (default), 144, 165 or 240 fps, with the game's
  simulation running at the same rate and at normal speed.
- **Resolution and view:** 4K and every other mode your screen offers; FOV slider up to 120.
- **Graphics options in the game's own menu:** frame rate, frame rate counter, texture
  filtering up to 16x, bloom strength, depth of field, vignette, film grain, color grading
  and fog on/off.
- **Distance and detail:** draw distance and object detail up to 400%, shadow distance up to 300%,
  and grass density. They scale the game's own settings, so 100 is the original.
- **Presets:** Clean Image, Original Look and Highest Quality.
- **Controllers:** Xbox 360 / One / Series, PlayStation 5 / 5 Edge / 4 / 3, Switch Pro and
  Joy-Cons, 8BitDo, Stadia, Luna and hundreds of other pads, by cable or Bluetooth.
  Plug in any time, with vibration. Any connected pad controls player 1.
- **Button icons that follow your device:** keyboard keys, Xbox buttons, or PlayStation
  buttons taken from the game's own PlayStation 3 artwork.
- **Backup panel:** F10 opens the same options over the game.


Where the options are
-------

Help & Options > Settings & Controls

| Page | Options |
| --- | --- |
| Settings & Controls | FOV (right end = 120) |
| Display Settings | Resolution, VSync, shadows, SSAO, FXAA, bloom (the game's own) |
| Display Settings > More Graphics Options | Frame rate, frame rate counter, texture filter, bloom strength, depth of field, vignette, film grain, color grading, fog |
| More Graphics Options > Distances and Presets | Draw distance, object detail, shadow distance, grass, button icons, more pads, presets |


Controllers and button icons
-------

- Every pad is read by SDL 2 (built into the DLL) and shown to the game as an Xbox pad.
- Button icons follow the last device you used. Set **Button Icons** to Xbox or PlayStation
  to fix them.
- Switch pads work by their labels: A confirms, B goes back.
- A pad whose buttons come out wrong: put a line for it in `gamecontrollerdb.txt` next to
  `IronBrigade.exe` ([SDL format](https://github.com/mdqinc/SDL_GameControllerDB)).
- **More Pads** off leaves only the game's own Xbox controller support.
- Still Xbox-only: the LB/RB arrows on pilot selection and LS/RS on the leaderboards.


Supported game versions
-------

| Build | Support |
| --- | --- |
| 25 September 2015 | Everything |
| 21 May 2015 | Everything except the in-menu pages (use F10) and PlayStation icons; connect pads before launch |

Any other build is detected and left alone. `IronBrigadeReborn.log` says which one you have.


Online co-op
-------

Everyone in a session should use the same frame rate (or 30, the original), or the games
drift out of step. Co-op has not been tested.


Building from source
-------

Everything is in `source/`. It builds a 32-bit Windows DLL from Linux, macOS or Windows
with [Zig](https://ziglang.org/) as the compiler.

```sh
pip install ziglang       # Zig 0.17
cd source
./get-deps.sh             # Dear ImGui and SDL 2.32.10, checksum-verified
./build.sh                # -> source/out/dinput8.dll
```

- `menu/` holds the new menu pages, written in Python syntax and compiled to Flash
  bytecode by `menu/build_menu.py` (writes `src/menu_data.h`). Nothing from the game's
  files is included; the pages are added to the game's own Options screen when it loads.
- `tools/gen_padmap.py` packs `third_party/gamecontrollerdb.txt` into `src/padmap_data.h`.


Credits
-------

- [SDL](https://www.libsdl.org/) and the [SDL Game Controller DB](https://github.com/mdqinc/SDL_GameControllerDB) (zlib licence)
- [Dear ImGui](https://github.com/ocornut/imgui) (MIT)
- Iron Brigade is by Double Fine Productions. This project is not affiliated with Double Fine.

Iron Brigade Reborn is released under the MIT License. See `LICENSE` and `THIRD-PARTY-NOTICES.txt`.


Changelog
-------

**3.2**
- Renamed from Graphics+ to Iron Brigade Reborn. Settings carry over.

**3.1**
- Controllers through SDL 2: PlayStation, Switch and most other pads, alongside Xbox.
- All connected pads control player 1.
- PlayStation button icons from the game's own artwork, L1/R1 labels on screens that had LB/RB drawn in.
- New Button Icons and More Pads options.

**3.0**
- Draw distance and detail sliders worked backwards: fixed.
- Shadow distance now only moves the far shadows; nearby shadows stay sharp.
- Object detail now also covers model detail.
- Edge smoothing removed (it made no visible difference). Bloom strength moved to the first page.

**2.0**
- Support for the September 2015 build.
- Options added to the game's own menu.
- PS5 / PS4 and Xbox One controller support, plug in any time.

**1.0**
- 120 fps simulation and rendering, 4K, FOV up to 120, effect toggles and the F10 panel.
