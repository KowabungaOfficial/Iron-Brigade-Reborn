# <img style="width: 52px; height: 52px;" src="images/logo.png"> Iron Brigade Reborn

Iron Brigade is back at full speed. Now with a true 120 fps (up to 240), 4K, a FOV slider up to 120, a borderless window, supersampling, more graphics options inside the game's own menus, working draw distance and detail sliders, support for almost every controller with matching button icons, split screen for up to four players on one PC, online co-op that players host themselves (listen server or P2P, with a world list and invite codes), and Vulkan through DXVK. The game from 2011 plays like new.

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

Iron Brigade Reborn is `dinput8.dll`, which sits next to the game (plus `ibr_net.dll` for
online play, and the `dxvk` folder for Vulkan). It runs the whole game at a higher rate (not just the camera: physics, weapons, enemies and timers
keep their original speed), adds a full page of graphics options to the game's own
Settings menu, and reads Xbox, PlayStation, Switch and most other controllers. No game
file is changed, and it works offline. (With an internet connection it looks for a newer version when the game starts;
that can be turned off, see [Updates](#updates).)


Installation
-------

1. Download the zip from the latest release on the [Releases](../../releases).
2. Copy `dinput8.dll`, `ibr_net.dll` and `dxvk` to the game directory next to `IronBrigade.exe`.
   (`ibr_net.dll` is only for online play: the world list, invite codes and P2P. The `dxvk` folder is for Vulkan.)
3. Start the game. In Display Settings, pick your resolution with the highest Hz listed.

From version 3.5.6 on, the mod offers newer versions itself: see [Updates](#updates).

To uninstall, delete `dinput8.dll`, `ibr_net.dll` and the `dxvk` folder (and `IronBrigadeReborn.ini`,
`IronBrigadeReborn.log` and `IronBrigade_d3d9.log`).


Linux and Steam Deck
-------

Iron Brigade Reborn runs on Linux and the Steam Deck through Proton (Steam's Windows compatibility layer), with the
same files as on Windows.

> [!NOTE]
> These steps haven't been tested on Linux or a Steam Deck yet. If something doesn't work, open an
> [issue](../../issues) and attach `IronBrigadeReborn.log`.

1. Install Iron Brigade in Steam. On a Steam Deck, do steps 2 and 3 in Desktop Mode (Steam button > Power > Switch to
   Desktop).
2. Open the game folder: in Steam, right-click Iron Brigade > Manage > Browse local files. It is the folder with
   `IronBrigade.exe` in it.
3. Download the zip from the latest release on the [Releases](../../releases) and copy `dinput8.dll`, `ibr_net.dll`
   and the `dxvk` folder from its `Iron Brigade Reborn` folder next to `IronBrigade.exe`.
4. Proton uses its own `dinput8.dll` unless it is told to load the one next to the game. In Steam, open Iron Brigade's
   Properties > General > Launch Options and put in:
   ```
   WINEDLLOVERRIDES="dinput8=n,b" %command%
   ```
5. Start the game. When the mod is loaded, `IronBrigadeReborn.log` appears next to `IronBrigade.exe`. On a Linux PC,
   if Steam doesn't offer Play: Properties > Compatibility > Force the use of a specific Steam Play compatibility tool,
   then pick Proton Experimental or the newest Proton.

To uninstall, delete the same files as on Windows and clear the launch options.

**On a Steam Deck**

- **Display Settings:** 1280x800. **Graphics Options:** Frame rate 60 (90 on a Steam Deck OLED) and Supersampling
  Off. Grass Distance at Original or Far keeps the frame rate up.
- **The F10 panel:** the Deck has no F10 key. On Iron Brigade's page in Steam, open the controller settings and set a
  back button (L4, say) to the keyboard's F10. The panel is where online co-op is hosted and joined.
- **Typing** an invite code or an address: STEAM + X opens the keyboard.
- The Deck's controls reach the game as an Xbox pad, so the button icons are Xbox, which match the Deck's A, B, X and Y.

**Notes for Linux**

- **Vulkan (DXVK):** Proton already draws Direct3D 9 with its own DXVK, so the game runs on Vulkan either way: with
  the setting on it uses the mod's DXVK 3.2.1 from the `dxvk` folder, with it off it uses Proton's.
- **Button icons:** Steam Input shows most controllers to the game as an Xbox pad, so Automatic picks Xbox icons. With
  a PlayStation pad, set **Button Icons** to PlayStation.
- **Online co-op** works as on Windows, and Linux and Windows players can play together (the same rules about versions
  apply). There is no Windows Firewall to allow.
- **Split screen** doesn't work on Linux: it puts each player's picture on the screen with a Windows feature (DWM
  thumbnails) that Proton doesn't have.


Features
-------

- **High frame rate:** 30, 60, 90, 120 (default), 144, 165 or 240 fps, with the game's
  simulation running at the same rate and at normal speed.
- **Resolution and view:** 4K and every other mode your screen offers; FOV slider up to 120, with the reticle moving lower as the FOV widens, the moment you change it (mid-mission too).
- **Ultrawide:** on screens wider than 16:9 (21:9, 32:9) the menus and HUD are shown whole instead of cut off at the
  top and bottom, the HUD's corner pieces sit at the screen's edges (an F10 switch keeps them in the middle), and the
  markers over the world line up with what they mark across the whole width.
- **Borderless window:** the game fills the screen without a frame, at your desktop
  resolution, so switching to other windows is instant. VSync works there too. Alt+Enter
  and the game's own Fullscreen setting switch between it and fullscreen.
- **Supersampling:** the game's own anti-aliasing, now in the menu: 2x draws twice the
  pixels, 4x four times, then scales the picture down. Very clean edges, heavy at 4K.
  Changes apply right away.
- **TAA (temporal anti-aliasing):** off by default. Smooths edges and the shimmer of thin things such as grass,
  railings and wires, by blending each frame with the ones before it, each drawn from a camera nudged by less than a
  pixel. Works on its own or together with FXAA and supersampling, with a TAA Sharpness slider. See [TAA](#taa).
- **Graphics options in the game's own menu:** frame rate, frame rate counter, texture
  filtering up to 16x, bloom strength, depth of field, vignette, color grading and fog
  on/off.
- **Shadows:** Shadow Quality High draws the sun's shadows on a map twice as fine as the game's (2432 texels across per
  cascade instead of 1216), which shows most in distant shadows. It takes effect when the game next starts.
- **Smoke and dust:** a switch for the smoke and dust clouds (smoke over fires and in the sky, dust from the trench
  and explosions). Fire, sparks and flashes stay.
- **Distance and detail:** draw distance and object detail up to 400% (at 400%, every model is drawn in full at any distance), shadow distance up to 300%.
  They scale the game's own settings, so 100 is the original.
- **Grass:** 0 to 100% sets how much grass there is, and Grass Distance how far it reaches:
  Original, or all grass out to 176, 336 or 496 units around you (Far, Very Far, Maximum).
  The game keeps grass in a grid of tiles around you; the mod makes that grid 31 by 31 tiles
  instead of 11 by 11 so Maximum has grass to draw. Further grass costs frame rate: at 4K with
  4x supersampling, 120 fps became about 105 on Very Far and about 67 on Maximum.
- **Grass brightness** (Graphics Options, under Grass Distance): the game lights its grass without shadows, so on
  sunny maps such as the Pacific it is much brighter than the ground it grows from, and with Grass Distance whole
  islands glow. The mod draws it at 50% by default; 100% is the game's own brightness (Original Look sets 100%).
- **Presets:** Clean Image, Original Look and Highest Quality.
- **Controllers:** Xbox 360 / One / Series, PlayStation 5 / 5 Edge / 4 / 3, Switch and Switch 2 Pro and
  Joy-Cons, GameCube, Wii U Pro, Steam Controller, 8BitDo, Flydigi, Stadia, Luna and hundreds of
  other pads, by cable or Bluetooth. Plug in any time, with vibration. Any connected pad controls player 1.
- **Controller sensitivity:** its own slider, next to the game's Mouse Sensitivity, so the
  stick and the mouse each turn the camera at their own speed.
- **Gyro aiming:** turn a DualSense, DualShock 4, Switch Pro, Joy-Con or any other controller with a gyro to aim, as
  directly as with a mouse. See [Gyro aiming](#gyro-aiming).
- **Button icons that follow your device:** keyboard keys, Xbox buttons, or PlayStation
  buttons taken from the game's own PlayStation 3 artwork.
- **Split screen:** 2 to 4 players on one PC, each with their own controller (or the keyboard and mouse), their
  own part of the screen and their own progress. See [Split screen](#split-screen).
- **Online co-op:** Internet (a listen server: the host's game is the server), P2P, your own network (LAN), or the
  game's own Steam co-op. Join from a world list, with an invite code, or by address. See [Online co-op](#online-co-op).
- **Vulkan (DXVK):** on by default. The game draws through [DXVK](https://github.com/doitsujin/dxvk), which runs
  Direct3D 9 on Vulkan; turning it off goes back to Windows' own Direct3D 9. See [Vulkan (DXVK)](#vulkan-dxvk).
- **Sound that keeps working:** turns the game's sound back up when Windows has its left and right channels at nothing
  (the Volume Mixer still shows 100% then), follows the Windows default sound device, and picks the sound back up
  when the device is reset or comes back (a monitor's or TV's HDMI/DisplayPort sound, a headset), instead of staying
  silent for the rest of the run. F10 shows where the sound is playing.
- **Updates:** a newer version is offered on the main menu, and installed only if you choose Yes. See
  [Updates](#updates).
- **Backup panel:** F10 opens the same options over the game.


Where the options are
-------

Help & Options > Settings & Controls

| Page | Options |
| --- | --- |
| Settings & Controls | Invert Camera Y, Controller Vibration, Mouse Sensitivity, Controller Sensitivity, FOV (right end = 120), the remapping pages, Gyro Aiming, Audio Settings, Display Settings, Graphics Options |
| Gyro Aiming | Gyro aiming (off, always on, while aiming), gyro sensitivity, gyro space, gyro calibration |
| Display Settings | Subtitles, brightness, resolution, fullscreen, borderless window, VSync, shadows, SSAO, FXAA, TAA, TAA sharpness, bloom on/off |
| Graphics Options | Frame rate, frame rate counter, supersampling, texture filter, shadow quality, shadow distance, draw distance, object detail, grass, grass distance, grass brightness, Vulkan (DXVK) |
| Graphics Options > More Options | Fog, smoke and dust, bloom strength, depth of field, vignette, color grading, button icons, more pads, HUD at screen edges, check for updates, presets (Clean Image, Original Look, Highest Quality) |

The game has no motion blur, chromatic aberration or lens flares to switch off. (The glow around muzzle flashes, fires
and mech engines is part of those effects; Bloom has its own switch and strength.)

Upload Error Reports is hidden to make room on Settings & Controls. The network setting for online co-op is in the
F10 panel, under Online.

The `-ssaa2x` and `-ssaa4x` launch options still work while Supersampling is set to Off;
a setting in the menu takes their place.


Updates
-------

A few seconds after the game starts, the mod asks GitHub for the latest release. If it is newer than yours, the main
menu shows this, once each time you start the game:

> **Update Available (3.5.6 → 3.6.0)**
> Would you like to download and install the latest update?
> [Yes] [No] [Never Show Again]

- **Yes** downloads the release's zip from GitHub, installs the files in it and starts the game again. Your settings
  (`IronBrigadeReborn.ini`) and saves are not touched.
- **No** closes the question until the next time you start the game.
- **Never Show Again** turns the check off. To turn it back on: Graphics Options > More Options > Check for Updates, or
  F10 > Updates.

Nothing is downloaded or installed unless you choose Yes. Esc (or B) stops a download. The download has to match the
size and SHA-256 that GitHub lists for the release, and every file is unpacked and checked before the first one is
replaced; if a file can't be replaced, the old ones are put back and the game says why. It works with the mouse, the
keyboard and a controller. The check itself only asks GitHub for the latest release and sends nothing but the mod's
version.


TAA
-------

Display Settings > TAA (and F10 > Edges and textures). Off by default.

- Each frame is drawn from a camera nudged by less than a pixel, in a pattern that repeats every 8 frames, and blended
  with the frames before it. Edges and thin things (grass blades, railings, wires, the trench's details) stop
  crawling and shimmering as you move.
- Moving things don't leave trails: the mod works out where each pixel was a frame ago from the depth of the scene and
  the camera's movement, and only blends colors the pixel's neighbours could have had. After a cut (a cutscene, a
  respawn) it starts over.
- Any mix works: TAA alone, TAA with FXAA, TAA with supersampling, or all three. With supersampling the blending
  happens after the picture is scaled down to your screen's size, which also keeps it within the memory a 32-bit game
  can use.
- It can make the picture a little softer than FXAA alone. The HUD and menus are not affected.
- **TAA Sharpness** (under TAA; 0 to 100, 50 by default) sharpens the result again, more where it is soft and less
  where edges already stand out (contrast adaptive sharpening). 0 leaves it as TAA makes it. The sharpening is done on
  a copy for the screen only, so it never builds up from frame to frame.
- Cost is small: at 4K with 4x supersampling the game still ran at 120 fps with TAA on.


Vulkan (DXVK)
-------

Graphics Options > Vulkan (DXVK), and F10 > Display. On by default.

- **On:** the game draws through DXVK 3.2.1 (the `dxvk` folder), which turns the game's Direct3D 9 into Vulkan.
  Frames reach the screen in step with the monitor, so motion can look smoother.
- **Off:** the game draws with Windows' own Direct3D 9, as it always did.
- A change takes effect the next time the game starts; until then the row reads RESTART GAME. Nothing in the game
  folder is swapped: the mod loads DXVK from the `dxvk` folder itself.
- If Vulkan can't run (the `dxvk` folder is missing, there is no Vulkan driver, or the graphics card is too old for
  DXVK, which needs Vulkan 1.3), the game starts on Direct3D 9 by itself and F10 says why.
- **Performance:** tested on a Radeon RX 9070 XT at 4K and 120 fps. Without supersampling both held 120 fps. With 2x
  supersampling Vulkan ran at about 116, and with 4x at about 70 where Direct3D 9 held 120. With heavy supersampling,
  turn Vulkan off. In a borderless window Vulkan also doesn't go above the monitor's refresh rate, even with VSync off.
  Split screen costs more: every player is a whole copy of the game. With four players walking around the ship on
  Vulkan, player 1 (4x supersampling) ran at about 60 fps and the others at 70 to 85.
- **Steam emulators:** the Goldberg emulator's `steam_api.dll` has, in some builds, an overlay that crashes the game
  under DXVK ("requested the Runtime to terminate it in an unusual way"). While Vulkan is on, the mod turns that
  overlay off with the emulator's own setting, `steam_settings\disable_overlay.txt`, and removes the file again when
  Vulkan is turned off.
- DXVK writes `IronBrigade_d3d9.log` next to the game and keeps its shader cache in `%LOCALAPPDATA%\dxvk`.
- Don't also put a `d3d9.dll` next to `IronBrigade.exe`: the mod loads DXVK itself.


Controllers and button icons
-------

- Every pad is read by SDL 3 (built into the DLL) and shown to the game as an Xbox pad. Up to 16 can be connected.
- On Automatic, button icons switch to a controller as soon as it is plugged in or picked up,
  and to the one still connected when another is unplugged. Set **Button Icons** to Xbox or
  PlayStation to fix them.
- Nintendo pads, and others with Nintendo's letters, work by their labels: A confirms, B goes back.
- Switch 2 controllers (and the GameCube ones for it) work over USB only. A GameCube adapter works with the driver that
  Dolphin's guide installs (Zadig, WinUSB), in the adapter's Wii U / Switch mode.
- PlayStation 3 pads need a driver on Windows: Sony's own, or [DsHidMini](https://github.com/nefarius/DsHidMini).
- Steering wheels, flight sticks and throttles without a button map are left out, or at least can't push the camera.
- A pad whose buttons come out wrong: put a line for it in `gamecontrollerdb.txt` next to
  `IronBrigade.exe` ([SDL format](https://github.com/mdqinc/SDL_GameControllerDB)).
- **More Pads** off leaves only the game's own Xbox controller support.
- **Controller Sensitivity** (Settings & Controls, under Mouse Sensitivity) sets how fast the right stick turns
  the camera, on the same scale as the game's Mouse Sensitivity (8.5 is the game's default). In
  the original game one setting drove both; Mouse Sensitivity now only sets the mouse. Whichever
  of the two you touched last turns the camera at its own speed.
- Still Xbox-only: the LB/RB arrows on pilot selection and LS/RS on the leaderboards.


Gyro aiming
-------

Help & Options > Settings & Controls > Gyro Aiming, or F10 > Gyro aiming. It is off until you turn it on.

- Works with any controller SDL reads a gyro from: DualSense, DualShock 4, Switch Pro, Joy-Cons (a pair aims with the
  right one), Steam Deck and others. Xbox controllers have no gyro.
- The gyro turns the camera directly, like a mouse: sensitivity 1.00 turns the camera as far as the controller turned
  (real world sensitivity), 2.00 twice as far. There is no dead zone and no smoothing in between, and Mouse
  Sensitivity, Controller Sensitivity and Invert Camera Y don't change it. The sticks work as usual alongside. The menu
  has steps of 0.25; F10 goes from 0.10 to 10.00.
- **Always On**, or only **While Aiming**: while the left trigger is held, or while you look through a sniper cannon's
  scope (press the right stick). In this game the left trigger fires the left arm's weapons, so While Aiming suits you
  if you aim with those.
- Zooming in (a narrower view) lowers the sensitivity in proportion, so the picture moves with your hand as before.
- **Player Space** (the default) works however the controller is held, flat or upright: turning it left or right turns
  the camera. World Space goes by where up is in the room for up and down too. Local Yaw counts only turns around the
  controller's own upright axis, Local Roll only leaning it to the side, like a steering wheel.
- Calibration is automatic while the controller rests. If the camera drifts all the same, put the controller down and
  choose **Gyro Calibration > Calibrate Now**: it takes two seconds without movement.
- Menus, dialogs and the F10 panel hold the camera still. In split screen every player's gyro turns their own camera, with
  the same settings for all.
- Steam Input passes a controller on as an Xbox pad without a gyro. For gyro aiming here, turn Steam Input off for
  the game (Properties > Controller). The Steam Deck's built-in controls normally only reach a game through Steam Input
  on SteamOS; there, Steam's own gyro-to-mouse does the same job.


Supported game versions
-------

| Build | Support |
| --- | --- |
| 25 September 2015 | Everything |
| 21 May 2015 | Everything except the in-menu pages (use F10) and PlayStation icons; connect pads before launch |

Any other build is detected and left alone. `IronBrigadeReborn.log` says which one you have.


Split screen
-------

Two to four players on one PC, in the game's own co-op.

1. On the title screen's main menu pick **Split Screen** (under Start Game). From the ship, go back to the title
   screen first (Esc or Start > Exit to Title Screen).
2. Each player presses **A** on their controller, or **Enter** on the keyboard to play with the keyboard and mouse.
   The first to join is player 1. **B** or **Esc** leaves again.
3. **Start** or **Space** starts. The game goes back to the title screen for a moment and comes back on the ship with
   the screen split: one above the other for two players (**Y** or **Tab** on the join screen switches to side by
   side), quarters for three or four.

The join screen also says where each player's progress is saved. Every player has their own part of the screen,
their own menus and their own HUD. To stop, go to **Help & Options > End Split Screen** (it is there only while split
screen is on) and press Start or Space; player 1 goes back to the title screen's main menu alone.

- **How it works:** Iron Brigade only plays co-op over the network, so each extra player gets a copy of the game of
  their own, started by player 1's and hidden behind it. The copies play co-op with each other through a link inside
  the mod, on this PC only: no internet, no Steam lobby, no second Steam account. It works with Steam in offline
  mode too (Steam itself still has to be running, as for any Steam game). Player 1's copy reads every controller,
  keyboard and mouse and passes each player's own on to their copy.
- **Progress:** each extra player keeps their own save in `%APPDATA%\Doublefine\IronBrigade Reborn\Player 2` (3, 4).
  The first time, it starts as a copy of player 1's progress.
- **The tutorial:** the game lets nobody into co-op before finishing it, so player 1's save needs to be past the
  tutorial.
- **Cutscenes and videos** fill the whole screen in every layout, shown from player 1's picture, then the screen
  splits again.
- **Sound** comes from player 1's copy only. The other copies have their own volume turned down (in their own saves),
  so nothing plays twice.
- **Settings:** the other copies use player 1's settings, with supersampling at most 2x and the original shadow quality.
- **Performance:** every player is a whole copy of the game. Four players at 4K need a strong PC; lower supersampling
  helps most.
- Needs Windows' desktop composition (always on since Windows 8). The extra copies use made-up player IDs and never
  talk to Steam.


Online co-op
-------

Players host games themselves: there is no server to rent. Pick how in **F10 > Online > Network** (it is saved as
`NetworkMode` in `IronBrigadeReborn.ini`):

| Network | How players connect |
| --- | --- |
| Internet (default) | A listen server: the host's game is the server everyone connects to. Your router is asked to open port 28650 (UPnP). If it can't, players connect through P2P instead. |
| P2P | No router ports needed: players connect through both routers, or through a relay behind strict firewalls or carrier-grade NAT. |
| Your Network (LAN) | Only players on your own network. Nothing goes over the internet. |
| Steam | The game's own Steam co-op, as it always was. |

**Hosting:** go to the ship as usual; the game makes your co-op game there. In F10 > Online, tick **Public** to put it
on the world list (or, on Your Network, on your network's list), or press **Let other players join** for an
invite-only game. Either way you get an 8-letter invite code (like `ABCD-EFGH`, with a Copy button) and your address
on your network.

**Joining:** from your own ship, open F10 > Online and type the invite code or an address (`192.168.1.20`, or
`203.0.113.5:28650`) and press **Join**, or press **Find games** for the world list and the games on your network.
From there it is the game's own co-op: the host picks the mission and everyone readies up.

- Everyone needs the mod (3.5.3 or later). Each player keeps their own frame rate and screen size. The game's simulation
  has to stay step for step between players, so with other players in a game every game updates 60 times a second;
  a player whose frame rate is higher still sees their own, each frame placed between the last two updates. The
  host's ship keeps the host's own rate until the first mission after someone joins. Playing alone, the game runs at
  your own frame rate as always. On the Steam setting, everyone still needs the same frame rate.
- The world list and invite codes go through public [Nostr](https://nostr.com/) relays, and P2P connections through
  [iroh](https://www.iroh.computer/) (with its public relays when a direct path can't be found), the same way as in
  Decksplash Revived. Only the game's lobby details are published: the host's name, the mission settings and how to
  connect.
- **Windows Firewall:** when Windows asks about Iron Brigade, choose Allow (tick Private and Public). If Cancel was
  pressed at some point, Windows keeps blocking other players from reaching a game you host, and F10 > Online says so.
  To fix it: Windows Security > Firewall & network protection > Allow an app through firewall > Change settings, and
  tick Private and Public for the `ironbrigade.exe` in your game folder (or delete the Block rules for it in Windows
  Defender Firewall with Advanced Security > Inbound Rules). Until then, players can still join you through P2P.
- **Steam emulators:** a copy of the game that runs with the Goldberg Steam emulator's `steam_api.dll` can only
  reach your own network, unless `steam_settings\disable_lan_only.txt` is next to that `steam_api.dll`. F10 > Online
  says so and has an **Allow internet** button that creates the file; restart the game afterwards.
- Online play is off while split screen is on.
- Steam's own invites (from the Steam overlay) only work on the Steam setting; elsewhere, share the invite code.
- Tested with two copies of the game on one PC: joining by address, by invite code through P2P, from the world list
  and from the network list, and playing a mission together. It has not yet been tried between two PCs over the
  internet.


Building from source
-------

Everything is in `source/`. It builds a 32-bit Windows DLL from Linux, macOS or Windows
with [Zig](https://ziglang.org/) as the compiler.

```sh
pip install ziglang cmake ninja   # Zig 0.17
cd source
./get-deps.sh             # Dear ImGui, GamepadMotionHelpers, and SDL 3.4.22 with libusb 1.0.30 (compiled here by build-sdl.sh)
./build.sh                # -> source/out/dinput8.dll
```

- `menu/` holds the new menu pages, written in Python syntax and compiled to Flash
  bytecode by `menu/build_menu.py` (writes `src/menu_data.h`). Nothing from the game's
  files is included; the pages are added to the game's own Options screen when it loads.
  `menu/build_pause.py` does the same for Split Screen in the main menu and End Split Screen in Help & Options (`src/pause_data.h`).
- Split screen: `src/split.cpp` (starting the other copies), `src/splitnet.cpp` (the local stand-in for Steam's lobbies
  and connections), `src/splitview.cpp` (putting every copy's picture on the screen) and `src/splitinput.cpp` (the join
  screen and passing each player's controller, keyboard and mouse to their copy).
- `tools/gen_padmap.py` packs `third_party/gamecontrollerdb.txt` into `src/padmap_data.h`.
- Gyro aiming: `src/gyro.cpp`, from the controller's reports to the game's camera.
- `src/renderer.cpp` picks the renderer when the game starts: DXVK from the `dxvk` folder, or Windows' Direct3D 9.
- Online co-op: `src/online.cpp` (the listen server, the lobby and connection calls the game makes to Steam, LAN
  discovery and the F10 panel) and `src/taa.cpp` for TAA. `p2p/ibnet` is `ibr_net.dll`, in Rust: the world list,
  invite codes and P2P tunnels. It builds for 32-bit Windows with Rust 1.91 or newer and
  [cargo-zigbuild](https://github.com/rust-cross/cargo-zigbuild):

  ```sh
  rustup target add i686-pc-windows-gnu
  cd source/p2p/ibnet
  cargo zigbuild --release --target i686-pc-windows-gnu   # -> target/i686-pc-windows-gnu/release/ibr_net.dll
  ```

  `vendor/` holds iroh, iroh-relay and n0-dns-resolver with only their Rust library (their C library targets don't
  link for 32-bit Windows). `tools/notices.py` writes the crate list in `THIRD-PARTY-NOTICES.txt`.


Credits
-------

- [SDL](https://www.libsdl.org/) and the [SDL Game Controller DB](https://github.com/mdqinc/SDL_GameControllerDB) (zlib licence)
- [libusb](https://libusb.info/) (LGPL 2.1 or later), which SDL uses for Switch 2 pads and GameCube adapters
- [GamepadMotionHelpers](https://github.com/JibbSmart/GamepadMotionHelpers) by Julian "Jibb" Smart (MIT): gyro calibration, player space and world space
- [Dear ImGui](https://github.com/ocornut/imgui) (MIT)
- `dxvk\d3d9.dll`: [DXVK](https://github.com/doitsujin/dxvk) 3.2.1, unmodified (zlib/libpng licence)
- `ibr_net.dll`: [iroh](https://github.com/n0-computer/iroh), [tokio](https://tokio.rs/), [rustls](https://github.com/rustls/rustls) and the other Rust crates listed in `THIRD-PARTY-NOTICES.txt`
- Iron Brigade is by Double Fine Productions. This project is not affiliated with Double Fine.

Iron Brigade Reborn is released under the MIT License. See `LICENSE` and `THIRD-PARTY-NOTICES.txt`.


Changelog
-------

**3.6.0**
- New: gyro aiming (Settings & Controls > Gyro Aiming, or F10) with any controller SDL reads a gyro from: DualSense, DualShock 4, Switch Pro, Joy-Cons, Steam Deck and others. The gyro turns the camera directly, like a mouse; sensitivity 1.00 turns it as far as the controller turned (real world sensitivity). Always on, or only while aiming (left trigger, or looking through a scope). Player space (the default) works however the controller is held; world space, local yaw and local roll are there too. Calibration is automatic while the controller rests, with Gyro Calibration > Calibrate Now if the camera drifts. A narrower view (a scope) lowers the sensitivity in proportion. In split screen each player's gyro turns their own camera. It is off until you turn it on.
- Settings & Controls has an eleventh row for it. The longer tips in the F10 panel now wrap instead of running across the screen.
- The controller library is now SDL 3 (3.4.22, the newest; it was SDL 2.32.10), with the newest list of community button maps. All controllers that worked before still do, with the same buttons and the same button icons.
- New controllers: Switch 2 Pro Controller, Joy-Con 2 and the Switch 2 GameCube controller (USB), GameCube adapters with the WinUSB driver, Wii U Pro Controller, Wii Remote with Nunchuk or Classic Controller, Steam Controller (old and new), PlayStation 3 pads with Sony's Windows driver, and Flydigi, newer 8BitDo and HORI Steam pads in their own modes.
- Fixed: with a PlayStation controller, the "press to use" prompts in the world (Customize Trench, Mission Briefing and so on) still showed Xbox buttons. They now show PlayStation buttons like the rest of the game.
- Fixed: on a single Joy-Con held sideways, A acted as B and X as Y. A Joy-Con (R) now goes by its letters, and a Joy-Con (L), which has arrows, by position.
- The most common cheap USB pads (DragonRise, sold under many names) now have their buttons in the right places instead of a guess.
- Steering wheels, flight sticks and throttles no longer take part as if they were a pad, or push the camera because a pedal or throttle rests at one end. Pads that SDL doesn't know, but that carry PlayStation or Nintendo buttons, now get the right icons and letters.
- Split screen: a controller that is unplugged or runs out of battery gets its player back when it returns, or any spare controller can take over by pressing a button. Before, that player had no controls for the rest of the session. The player's soldier or trench also no longer keeps walking after the controller has gone.
- Split screen: player 1's button icons follow player 1's own controller from the start, not the one plugged in last.
- Up to 16 connected controllers (8 before). Vibration stops when the game is closed. `gamecontrollerdb.txt` also works when the game folder's name has letters that aren't in English.
- Tested: all 873 community button maps give the same buttons as in 3.5.6 (apart from the Joy-Con fix); over 20 kinds of controller, simulated down to the data they send, with every button, the sticks, vibration and unplugging; and in the game with virtual controllers, alone and in split screen. Gyro aiming: DualSense, DualSense Edge, DualShock 4, Switch Pro and Joy-Cons (alone and as a pair), simulated with their factory calibration, drift, noise and the tremor of a hand, and turned by known angles; and in the game on foot, in the trench, through a sniper cannon's scope, in menus and in split screen. No real controllers were at hand, and the Switch 2, Steam and Flydigi ones could not be simulated, so please [report](../../issues) one that doesn't work.

**3.5.6**
- Fixed: Enter, Esc and mouse clicks did nothing in the game's menus, so only a controller worked ([#17](../../issues/17)), and closing the game left it running without a window, with its sound still playing ([#18](../../issues/18)). Both had the same cause and came with 3.5.5 on Vulkan, when the game started in fullscreen and then went to a window (with Borderless Window off): DXVK puts its own message handler on the game's window in fullscreen, and couldn't take it off again because the mod's was on top of it. The game's window then no longer passed on any messages: no keys and clicks for the menus, and no word that the window had closed. The mod's handler now goes in when the game creates its window, underneath anything that is added later.
- Fixed: flickering and jittering grass and particles in online games ([#16](../../issues/16)). Online, the game updates 60 times a second and frames in between are made by moving everything to where it is at that moment. Each patch of grass was matched with "the same draw" of the update before, so whenever a patch came into view or left it, all the others were matched with a neighbour and jumped for a frame. Particles were matched by chance, or not at all and then drawn from a different camera than the world around them: smoke and glows shook, and now and then one flashed across the screen. In-between frames are now made from one exact camera for everything: the world, grass, lights, shadows and particles move together, and each particle is put where its own speed has it at that moment.
- Frames between two updates are now spaced evenly. Before, whenever updates and frames drifted past each other, one frame could show the same moment as the last and the next one jumped twice as far.
- Fixed: with TAA on, the whole picture shook by up to half a pixel every frame, in single-player too, which showed most on grass, wires and other thin things. TAA draws each frame a fraction of a pixel apart, and looked up the frames before it in the wrong place by exactly that much. The picture now stands still, and is a little sharper.
- New: updates. A few seconds after the game starts, the mod looks on GitHub for a newer version and offers it on the main menu: Yes downloads and installs it and starts the game again, No asks again next time, Never Show Again turns it off. Nothing is downloaded or installed unless you choose Yes, and settings and saves are kept. See [Updates](#updates).
- Check for Updates is on the More Options page (and in F10 > Updates). To make room, Vulkan (DXVK) moved from More Options to Graphics Options, above the More Options button.
- Tested in game at 4K: the menus by keyboard and mouse and closing the game, in fullscreen, in a window and borderless, on Vulkan and on Direct3D 9; two players in a co-op mission, measuring consecutive frames; split screen; and an update from GitHub from question to restart, including a cancelled and a failed one.

**3.5.5**
- Fixed: no sound at all, while the Windows Volume Mixer showed the game at 100%. Besides the slider the Volume Mixer shows, Windows keeps a volume for each of a program's channels (left, right) and remembers it from run to run; it had the game's channels at 0%, so the game's sound reached Windows and was mixed in at nothing. The mod now checks the game's channels the moment the game starts its sound (and whenever the sound output is reopened) and turns them back to 100% if they are all at nothing. On the PC this was found on, a recording of what Windows sent to the speakers was silent while the game played; with the channels back up the sound came through, and with them set back to 0% on purpose, the release build turned them up again before the title screen. What set them to 0% in the first place is not known.
- Fixed: the game could also go silent for the rest of the run in another way. It starts its sound engine (FMOD) once, on the sound device Windows has as its default at that moment, and never looks at it again. If that device was reset or went away and came back after the game started (a monitor's or TV's HDMI/DisplayPort sound does this when the screen changes mode, wakes or is switched; so do a change in the Windows sound settings and some remote desktop programs), the game kept sending its sound to a device that no longer took it. The game's sound now picks itself back up within about a second: the mod notices (Windows' own word on its devices, and a check every 2 seconds that the game's sound still reaches Windows) and reopens the sound output on the device Windows has now. Every sound keeps playing.
- The game now follows the Windows default sound device: switch the default (say from speakers to a headset) and the game's sound moves with it, as other programs do.
- If there is no sound device at all at the moment the game starts its sound (a monitor's sound gone for a second while the screen changes mode), the game waits up to 5 seconds for one to come back. Before, it turned its sound off for the whole run.
- If the game's sound engine fails to start, it is started again in stereo, then with each Windows sound output in turn (WASAPI, DirectSound, Windows Multimedia), instead of no sound for the whole run.
- F10 > Sound shows the device the game's sound is playing on, and IronBrigadeReborn.log says what the sound engine got.
- Tested on a PC whose only sound device is a monitor's DisplayPort sound, measuring the game's own sound level in Windows: the device's format changed on the title screen and in the middle of a co-op mission, the device gone for 2 seconds and back, and the device gone for 2 seconds just as the game started its sound. Without the fix, the format change silenced the game for the rest of the run; with it, the sound was back within about a second each time.

**3.5.4**
- Ultrawide screens (anything wider than 16:9, such as 2560x1080, 3440x1440 or 5120x1440). The game fitted its menus and HUD to the screen's width, so on a wider screen it cut off their top and bottom: the title, the main menu's heading and parts of the HUD were off-screen. They are now shown whole, at the screen's height.
- The HUD's corner and side pieces move out to the screen's edges, the way the game moves them in for 4:3 screens: the weapon bars, emplacements, health gauge, kills and XP, voice chat, the ship's rank and pilot list, the selected mission and its countdown, text chat, system messages and the loading screen's tip. The "you're down" overlay covers the whole width. Menus (pause, options, the mission board, mission results) stay in the middle at 16:9, with the world or black at the sides. Turning off **HUD at screen edges** (Graphics Options > More Options, and the F10 panel; on by default) keeps the HUD in the middle instead.
- Markers over the world (names over trenches and people, objectives, the ship's signs) are placed where the world point is on the screen. The game placed them for a 16:9 picture, so on a wide screen they sat too far above or below what they mark.
- Fixed: the 3D picture could come out stretched sideways (people looked wide) on a wide screen. The game gives each camera the size of its window when the camera is made, and a camera made before the window changed size kept the old shape. Cameras now take the window's current size, so a wider screen shows more of the world at the sides (the field of view stays the same up and down).
- Where no world is drawn behind a menu (the title screen), the sides are black instead of grey.
- 16:9 and 16:10 screens are unchanged (on 16:10, markers now line up exactly too). Split screen keeps its HUD in the middle of each player's part. Tested in game at 3440x1440 (title, menus, the mouse in menus, the ship, a co-op mission and its results) and at 3200x900, 32:9 (title, menus, the ship).

**3.5.3**
- Online co-op no longer needs everyone at the same frame rate. Players with other players in their game all update the game 60 times a second (the game's simulation has to stay step for step between players), and a player whose frame rate is higher still sees their own: the game draws frames between updates, with every model, bone and the camera placed between the last two updates (smoothed frames). A player at 60 or below just sees their own rate. Smoothing turns itself off where it can't help: at or below 60 fps, or when the screen shows no more frames than there are updates. In testing, a host at 120 fps and a player set to 240 fps (on a 120 Hz screen) stayed in step through two whole missions, both drawing 120 fps. Different screen sizes and shapes were already fine.
- The rate changes only while a level loads, so nothing on the host's ship slows down when someone joins: the ship keeps the host's rate until the first mission, and a player who joins takes that rate for the ship. When the others leave, the host goes back to their own rate at the next load. Playing alone, the game runs at your own frame rate as always. On the Steam setting, everyone still needs the same frame rate.

**3.5.2**
- Fixed: Draw distance above 100% did nothing in many missions, and Object detail only raised model detail, not materials. The game takes each of these from three places (its settings file, the level and the current scene) and goes by the smallest; the mod only raised the first one. Many missions lower the scene's value (the Swamp asks for 80% draw distance), so that lower value still won. The mod now raises the smallest and sets all three to it. In testing on the Swamp, bushes and plants on the far hill kept their full materials at Object detail 400% instead of turning into flat dark shapes.
- New: with Object detail at its maximum (400%), every model is drawn in its full-detail version at any distance. Walls, bridges and other large pieces used to switch to simpler versions within sight even at 400%, which shows as pop-in when you drive towards them. Any lower setting leaves the game's simpler distant versions as they were. In testing at 4K on Vulkan, the game held its 120 fps cap with it on or off.

**3.5.1**
- Fixed: with Vulkan on, TAA and TAA Sharpness did nothing. The TAA passes ran (and cost frame rate), but the game kept showing its own picture. After the TAA pass, DXVK puts the game's drawing state back without going through the mod, so the mod lost track of where to hand the TAA picture to the game. TAA and its sharpening now look the same on Vulkan as on Direct3D 9: in testing, sharpness 100 made fine detail about 1.8 times as crisp as sharpness 0 on both.
- The same goes for the F10 panel and the frame rate counter: after drawing them, the mod reads the game's state back, so texture filtering and the rest stay right on Vulkan.

**3.5.0**
- New: Vulkan (DXVK), on by default. The game draws through DXVK 3.2.1, which runs Direct3D 9 on Vulkan, from the new `dxvk` folder in the zip. Turn it off in Graphics Options > More Options (or F10 > Display) to go back to Windows' own Direct3D 9; it takes effect when the game starts again. If Vulkan can't run on a PC, the game starts on Direct3D 9 by itself.
- With Vulkan on, the Goldberg Steam emulator's overlay (in the copies of the game that use that emulator) is turned off with its own setting, because it crashes the game under DXVK. Turning Vulkan off turns it back on.
- Fixed: if the game's window wasn't in front when the game started (started behind another window, or clicked away from while it loaded), the mouse never turned the camera for the rest of that session, even after clicking into the game. The game asks Windows for the mouse only once, at startup; the mod now picks the mouse up as soon as the window is in front.
- The More Options page has a twelfth row; on it, Back and the controller hints sit a little lower.

**3.4.1**
- The reticle moves the moment you change the FOV, mid-mission too (in the menus or F10). It used to keep the FOV the mission started with until the next mission or reload.
- Fixed: in co-op, players with different FOVs (any above the default 79), or one changing it mid-mission, could fall out of step and get "Game state authentication failure". Every player's game works out every trench's aim, and each game moved all of them with its own FOV setting. Each trench's aim now follows that player's own camera, which every game has the same (each player's FOV travels with their input).
- New: TAA Sharpness on the Display Settings page (under TAA) and in the F10 panel, 0 to 100, 50 by default. It sharpens the TAA picture again, more where it is soft and less where edges already stand out; the history TAA blends with stays unsharpened, so it doesn't build up. 0 leaves TAA as it was.
- The Display Settings page has a twelfth row; on it, Back, Save and the controller hints sit a little lower.

**3.4.0**
- New: split screen for 2 to 4 players on one PC, from Split Screen in the title screen's main menu (under Start Game). Each player joins with A on their own controller, or Enter on the keyboard to play with the keyboard and mouse; the screen splits one above the other or side by side for two players, in quarters for three or four. Every player has their own view, menus, HUD and progress. Each extra player plays in a copy of the game of their own, joined to player 1's co-op game through a link inside the mod (no internet or Steam lobby needed). Works with Steam in offline mode. Cutscenes and videos show over the whole screen. Sound comes from player 1's copy. End it from Help & Options > End Split Screen.
- New: online co-op that players host themselves. F10 > Online > Network picks how: Internet (default; a listen server, where the host's game is the server everyone connects to, with the router asked to open port 28650 and P2P when it can't), P2P (no router ports: through both routers, or a relay), Your Network (LAN) or Steam (the game's own Steam co-op, as before). On the ship, tick Public to put your game on the world list, or press Let other players join for an invite-only game; both give an 8-letter invite code. Others join with the code, an address, or from Find games (the world list and your network's list). The world list, invite codes and P2P need the new `ibr_net.dll` next to `dinput8.dll`. The panel also says when Windows Firewall blocks players from reaching you, and when a Steam emulator's LAN-only setting keeps the game off the internet (with a button to allow it).
- New: TAA (temporal anti-aliasing) on the Display Settings page and in the F10 panel, off by default. It smooths edges and the shimmer of grass, railings and wires by blending each frame with the ones before it, drawn from a camera nudged by less than a pixel, and it leaves no trails behind moving things. Works with FXAA and supersampling, in any mix.
- New: Grass Brightness on the Graphics Options page (under Grass Distance) and in the F10 panel, 50% by default. The game lights its grass without shadows, so on sunny maps it was far brighter than the ground (and the mech standing in it), and with Grass Distance whole islands glowed. 100% is the game's own; Original Look sets it.
- The log now says which sound device the game plays on, and if Windows had the game muted or at zero in its Volume Mixer it is turned back up.
- Fixed: at a wide FOV the reticle's spot depended on the shape of the screen. Every player's game works out every player's aim through it, so players with differently shaped pictures (split screen, or a wide screen online) could fall out of step in co-op. The spot now depends on the FOV only, as on a 16:9 screen.
- Fixed: dragging a slider with the mouse all the way to the right stopped at 97% of its range (389 of 400, 292 of 300, 97 of 100). The game moved the handle up to 223 units but read its position as if the bar were 230 long; both now use the same length, so the right end is the maximum. This fixes every slider in the options, the game's own (FOV, sensitivity, brightness, volume) included.
- New: Shadow Quality on the Graphics Options page. High draws the sun's shadows on a shadow map twice as fine as the game's (2432 instead of 1216 texels across, for each of its two cascades), which shows most in distant shadows. It takes effect when the game next starts. Highest Quality sets High.
- New: Smoke and Dust on the More Options page, next to Fog. Off hides the smoke and dust clouds (smoke over fires and in the sky, dust kicked up by the trench and explosions); fire, sparks, flashes and the Tubes' electricity stay.
- The Graphics Options page has twelve rows and More Options eleven, to make room.
- The title screen's main menu no longer lists Exit to Title Screen (it is the title screen); the pause menu in game keeps it.
- The split screen join screen says where each player's progress is saved: player 1 on the game's own save, players 2 to 4 in `%APPDATA%\Doublefine\IronBrigade Reborn\Player 2` (3, 4).
- (3.3.7 was not released on its own; its changes are the ones above.)

**3.3.6**
- Grass reaches much further. New Grass Distance setting on the Graphics Options page: Original, Far (176 units), Very Far (336) and Maximum (496), almost three times as far as 3.3.5 could go. The game keeps grass in a grid of tiles that moves with you; the grid is now 31 by 31 tiles instead of 11 by 11, so there is grass out there to draw. The Grass slider is back to 0 to 100 and sets only how much grass there is. A Grass setting above 100 from 3.3.5 becomes Far. Highest Quality sets Maximum.
- Fewer menus to click through: Graphics Options is now a button on the Settings & Controls page, and the added settings fit on two pages (Graphics Options and More Options, which also holds the presets) instead of three pages reached through Display Settings.
- Borderless Window moved to Display Settings, right under Fullscreen.
- The settings pages share one background with a heading and ten even rows, and every setting sits centered on its row. Rows that hold a single button no longer have the column line running through them.
- Upload Error Reports is hidden to make room on Settings & Controls.
- Fixed: on Display Settings, VSync, Shadow Mapping, SSAO, FXAA and Bloom sat a little above the middle of their rows.

**3.3.5**
- The Grass slider now goes up to 400. Each kind of grass used to stop at its own short distance (23, 50 or 75 units in the first level), so only the ground near you had grass. Above 100 it reaches further, and at 400 all grass is drawn out to 176 units around you. That is the edge of the area the game keeps grass in, which moves with you. 100 and below work as before. Highest Quality now sets 400.

**3.3.4**
- The reticle sits lower at wide FOV settings, so it isn't up near the horizon at 120. It moves with the FOV: nothing changes at the default 79, and at 120 it sits about a sixth of the screen height lower. Your shots still land inside it, because the game aims through the reticle. A FOV change made during a mission applies from the next mission or reload (the HUD places its reticle when it starts).
- The log now notes each time the reticle is hidden or shown, and what did it, to help track down reports of the reticle disappearing.
- New: Controller Sensitivity, on the Settings & Controls page under FOV (and in the F10 panel). The game used its one Mouse Sensitivity for the mouse and the right stick alike; now the stick has its own. It is on the same scale as the game's slider, and starts at the game's default, 8.5.
- Fixed: the tutorial's "look up" step no longer turns Invert Camera Y on. The game took the first look input it saw as the player's preference, so moving the mouse down there inverted the camera and saved the setting. Invert Camera Y now stays as set in Options.
- Fixed: the FOV setting could shrink by itself (from 120 to about 105 across) when the options screen opened during a display change, such as switching borderless window or supersampling. The screen reads the FOV and writes it straight back, and the two steps could use different screen shapes. A value that comes back unchanged now keeps the setting exactly.

**3.3.3**
- Fixed: after pausing, loading or a checkpoint, moving things in missions could look choppy. The game draws a frame each time either of two clocks ticks: its game clock, and a second one that keeps the pause screen moving. A pause or load let the two drift apart, so the game also drew frames with nothing new in them (120 updates spread unevenly over 130 to 240 frames a second). The mod now keeps the two in step, so every frame shows one game update again.
- Fixed: scripted camera moves, like the pan from your pilot to behind the trench after picking a pilot, ran at 30 frames a second. The game posed the camera at whole frames of a 30-frames-a-second camera track, so at 120 the camera held still for four frames and then jumped. It now poses the camera at the exact time on every update.

**3.3.2**
- Button icons on Automatic switch as soon as a controller is plugged in, not only once you press something on it, and switch to the controller that is left when one is unplugged.

**3.3.1**
- Fixed: Show Frame Rate, the F10 panel, supersampling, texture filtering and PlayStation button icons stopped working a moment after the game started. Windows' Direct3D rewrites the game's function table after every display change, which unhooked the mod; it now hooks back in right away.
- Fixed: supersampling no longer makes the screen reset over and over, and F10 no longer freezes the controls behind a panel you can't see.
- The title screen, videos and loading screens now run at your chosen frame rate instead of 1000+ fps.
- Removed the Film Grain option: the game never draws film grain, so the option had nothing to switch.

**3.3**
- Borderless window option. It runs at your desktop resolution, keeps VSync, and switches with Alt+Enter.
- Supersampling option (Off, 2x, 4x): the game's own anti-aliasing, switchable while playing.
- The extra settings now take three pages: Frame Rate and Display, More Options, and Presets.

**3.2**
- Runs at 120 fps by default (choose 30 up to 240), with the whole game running at that rate and at normal speed.
- 4K and every other resolution your screen offers. FOV slider goes up to 120.
- New options in the game's own Display Settings menu: frame rate, frame rate counter, texture filtering up to 16x, bloom strength, depth of field, vignette, film grain, color grading and fog.
- Draw distance and object detail up to 400%, shadow distance up to 300%, and grass density.
- Presets: Clean Image, Original Look and Highest Quality.
- Works with Xbox, PlayStation 5 / 4 / 3, Switch Pro, Joy-Cons, 8BitDo and hundreds of other controllers, with vibration. Plug in any time. Every connected pad controls player 1.
- Button icons match the device you're using: keyboard, Xbox, or PlayStation buttons taken from the game's own PS3 artwork.
- F10 opens the same options over the game.
