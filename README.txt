IRON BRIGADE REBORN 3.2
=======================

INSTALL
1. Open the folder that contains IronBrigade.exe.
2. Copy dinput8.dll into it, next to IronBrigade.exe. Replace the old one.
3. Start the game.

No game files are changed. To uninstall, delete dinput8.dll
(and IronBrigadeReborn.ini / IronBrigadeReborn.log, which it creates).

WHERE THE OPTIONS ARE
Help & Options > Settings & Controls
- FOV: the slider's right end is 120 degrees.
- Display Settings > MORE GRAPHICS OPTIONS:
  frame rate, frame rate counter, texture filter, bloom strength,
  depth of field, vignette, film grain, color grading, fog.
- MORE GRAPHICS OPTIONS > DISTANCES AND PRESETS:
  draw distance, object detail, shadow distance, grass, button icons,
  more pads on/off, and one-click presets.
VSync, shadows, SSAO, FXAA and bloom on/off stay on the Display Settings page.
Motion blur and chromatic aberration are not in this game.

THE SLIDERS (100 = the game's original)
- Draw distance: higher keeps smaller objects visible further away.
- Object detail: higher keeps full-detail models and materials further away.
- Shadow distance: higher makes the sun cast shadows further away. Shadows
  near you stay exactly as sharp as before.
- Grass: 0 turns grass off, 100 is the original amount.
- Bloom: 0 is no glow, 200 is twice the original.
These scale the game's own settings for each level, so the game's changes
during missions and cutscenes still happen.
Film grain only shows in scenes where the game uses it.

UPDATING FROM GRAPHICS+ (3.1 AND OLDER)
The mod is now called Iron Brigade Reborn. Your GraphicsPlus.ini is
renamed to IronBrigadeReborn.ini the first time you start the game, so
your settings stay.

UPDATING FROM 3.0
The PlayStationPad setting is now MorePads (on unless you had turned
PlayStation support off).

UPDATING FROM 2.0
In 2.0, draw distance and detail worked backwards: raising them made
things worse. 3.0 fixes that and resets those sliders (and shadow distance)
to 100 once. Edge smoothing is gone: it made no visible difference.

FIRST LAUNCH
- Display Settings > Resolution: pick 3840x2160 with the highest Hz listed.
  At 60 Hz you can only see 60 frames, whatever the game runs at.
  If 120 Hz is missing, first set it in Windows:
  Settings > System > Display > Advanced display.
- Frame rate is 120 to begin with. A new rate needs a game restart.

CONTROLLERS
- Works with Xbox 360 / One / Series, PlayStation 5 / PS5 Edge / PS4 / PS3,
  Switch Pro and Joy-Cons, and most other pads (8BitDo, Stadia, Luna,
  generic USB pads). Cable or Bluetooth. Plug in or swap any time.
  The controller library SDL 2.32 is built into dinput8.dll.
- Every connected controller acts as player 1: just pick one up.
- Vibration works on every pad that has it.
- Switch pads: the buttons work as labelled (A confirms, B goes back).
- A pad whose buttons come out wrong: add a line for it to a file named
  gamecontrollerdb.txt next to IronBrigade.exe (SDL's format; the
  "SDL2 Gamepad Tool" can make one). Pads without any button map get the
  most common layout.
- Steam Input or DS4Windows can stay on. If they are on and you want
  PlayStation icons, set BUTTON ICONS to PLAYSTATION.
- MORE PADS OFF leaves only the game's own Xbox controller support.

BUTTON ICONS
- The on-screen buttons follow what you use:
  keyboard and mouse: the game's own key pictures;
  Xbox and most pads: Xbox buttons;
  PlayStation pads: Cross, Circle, Square, Triangle, L1/R1, L2/R2 and
  the sticks, taken from the game's own PlayStation 3 artwork.
- MORE GRAPHICS OPTIONS > DISTANCES AND PRESETS > BUTTON ICONS:
  AUTOMATIC (follows the last pad you used), XBOX or PLAYSTATION.
- Still Xbox-only: the LB/RB arrows on the pilot selection screen and LS/RS
  on the leaderboards. Start and Select show the PS3 START and SELECT pictures.
- A tutorial message already on screen keeps its icons; the next one
  matches the device you are using.

OFFLINE
Single-player needs no internet, and neither does this mod. The game's
own Steam check is untouched.

ONLINE CO-OP
Everyone must use this mod at the same frame rate, or set it to 30.
Otherwise the games will go out of step. Co-op has not been tested.

IF SOMETHING GOES WRONG
- Below your chosen rate at 4K: set draw distance and object detail back
  to 100, then turn off SSAO, then shadows, then lower the resolution.
- Game speed or behavior looks wrong: set Frame rate to 30 and restart.
  That is the original timing.
- MORE GRAPHICS OPTIONS is missing: press F10 for a panel with the same
  options, and look at IronBrigadeReborn.log.
- Supported builds: 25 September 2015 (everything) and 21 May 2015
  (F10 panel instead of the menu pages, no PlayStation icons; connect
  controllers before launch). Any other build is left alone.
- The connected controllers are listed in the F10 panel and in
  IronBrigadeReborn.log.
- Windows or an antivirus may question dinput8.dll because it is unsigned.
  The full source is at github.com/KowabungaOfficial/Iron-Brigade-Reborn.

LICENCES
Iron Brigade Reborn is MIT licensed (LICENSE). SDL 2 and the SDL Game
Controller DB are used under the zlib licence, Dear ImGui under MIT
(THIRD-PARTY-NOTICES.txt).
