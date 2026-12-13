IRON BRIGADE REBORN 3.4.0
=========================

INSTALL
1. Open the folder that contains IronBrigade.exe.
2. Copy dinput8.dll into it, next to IronBrigade.exe.
3. Start the game.

No game files are changed. To uninstall, delete dinput8.dll
(and IronBrigadeReborn.ini / IronBrigadeReborn.log, which it creates).

WHERE THE OPTIONS ARE
Help & Options > Settings & Controls
- Invert Camera Y, Controller Vibration, Mouse Sensitivity, Controller
  Sensitivity, FOV, the remapping pages, Audio Settings, Display Settings
  and GRAPHICS OPTIONS, all on one page.
- FOV: the slider's right end is 120 degrees.
  Above the default 79 the reticle moves lower, and the guns still aim
  where it points.
- CONTROLLER SENSITIVITY (under Mouse Sensitivity): how fast the right
  stick turns the camera, on the same scale as MOUSE SENSITIVITY (8.5 is
  the game's default). MOUSE SENSITIVITY now only sets the mouse.
- Invert Camera Y stays as you set it. (The game's tutorial used to turn it
  on if your first look was downwards.)
- Upload Error Reports is hidden to make room.
- Display Settings: subtitles, brightness, resolution, fullscreen,
  BORDERLESS WINDOW, VSync, shadows, SSAO, FXAA, bloom on/off.
- GRAPHICS OPTIONS: frame rate, frame rate counter, supersampling,
  texture filter, shadow quality, shadow distance, draw distance, object
  detail, grass, grass distance.
- GRAPHICS OPTIONS > MORE OPTIONS: fog, smoke and dust, bloom strength,
  depth of field, vignette, color grading, button icons, more pads on/off,
  and three one-click presets.
- Dragging a slider all the way to the right gives its maximum.
Motion blur and chromatic aberration are not in this game.

BORDERLESS WINDOW
- The game fills the screen without a frame, so switching to other
  windows is instant. It runs at your desktop resolution.
- VSync on the Display Settings page works here too.
- Alt+Enter and the game's own Fullscreen setting switch between this and
  fullscreen. Turning Borderless off goes back to fullscreen.

SUPERSAMPLING
- The game's own anti-aliasing: it draws the picture larger and scales it
  down. 2X draws twice the pixels, 4X four times.
- Very clean edges, but heavy: at 4K, 4X means drawing an 8K picture.
  At 1080p or 1440p it is affordable on most recent graphics cards.
- Changes apply right away (the screen goes black for a moment).
- The -ssaa2x and -ssaa4x launch options still work while it is OFF.

THE SLIDERS (100 = the game's original)
- Draw distance: higher keeps smaller objects visible further away.
- Object detail: higher keeps full-detail models and materials further away.
- Shadow distance: higher makes the sun cast shadows further away. Shadows
  near you stay exactly as sharp as before.
- Grass: how much grass there is. 0 turns grass off, 100 is the original.
- Bloom: 0 is no glow, 200 is twice the original.
These scale the game's own settings for each level, so the game's changes
during missions and cutscenes still happen.

SHADOW QUALITY
- HIGH draws the sun's shadows on a map twice as fine as the game's
  (2432 instead of 1216 texels across, for each of its two shadow
  cascades). It shows most in distant shadows, which Shadow distance
  stretches over a larger area. The soft edges of shadows are the game's
  own shadow filtering and stay soft.
- Takes effect the next time the game starts.
- Finer maps are not offered: the game is a 32-bit program and runs out
  of memory with them at 4K with 4X supersampling.

SMOKE AND DUST
- OFF hides smoke and dust clouds: smoke over fires and in the sky, dust
  kicked up by the trench and by explosions. Fire, sparks, flashes and
  the Tubes' electricity stay.
- Fog has its own switch. Smoke and dust are drawn at full resolution
  (with supersampling, at the supersampled size), and the game's own
  particle and texture quality settings are already at their highest.

GRASS DISTANCE
- ORIGINAL: each kind of grass stops at its own short distance, as in the
  original game.
- FAR, VERY FAR, MAXIMUM: all grass is drawn out to 176, 336 or 496 units
  around you.
- Further grass costs frame rate. In testing at 4K with 4X supersampling,
  120 fps became about 105 on VERY FAR and about 67 on MAXIMUM.

GRASS BRIGHTNESS (F10 PANEL)
- The game lights its grass without shadows, so on sunny maps it is much
  brighter than the ground it grows from. The mod draws it at 50% by
  default; 100% is the game's own brightness.

SPLIT SCREEN (2 TO 4 PLAYERS ON ONE PC)
1. Pick SPLIT SCREEN in the title screen's main menu (under Start Game).
   From the ship, go back to the title screen first.
2. Each player presses A on their controller, or Enter on the keyboard to
   play with the keyboard and mouse. The first to join is player 1.
   B or Esc leaves again. Y or Tab: two players one above the other, or
   side by side. Three or four players get quarters.
3. Start or Space starts. The game goes back to the title screen for a
   moment and comes back split.
- To stop: Help & Options > END SPLIT SCREEN (there only while split
  screen is on), then Start or Space.
- Each extra player plays in a copy of the game of their own, hidden behind
  player 1's and joined to player 1's co-op game through a link inside the
  mod. No internet, Steam lobby or second account is needed, and it works
  with Steam in offline mode (Steam itself still has to be running).
- Each extra player keeps their own progress, in
  %APPDATA%\Doublefine\IronBrigade Reborn\Player 2 (3, 4). The first time
  it starts as a copy of player 1's.
- The game only allows co-op after the tutorial: player 1's save needs to
  be past it.
- Cutscenes and videos fill the whole screen in every layout.
- Sound comes from player 1's copy only.
- The other copies use player 1's settings with supersampling at most 2X.
  Every player is a whole copy of the game: four players at 4K need a
  strong PC, and lower supersampling helps most.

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
- GRAPHICS OPTIONS > MORE OPTIONS > BUTTON ICONS:
  AUTOMATIC (switches to a controller as soon as it is plugged in or
  used, and to the one still connected when another is unplugged), XBOX
  or PLAYSTATION.
- Still Xbox-only: the LB/RB arrows on the pilot selection screen and LS/RS
  on the leaderboards. Start and Select show the PS3 START and SELECT pictures.
- A tutorial message already on screen keeps its icons; the next one
  matches the device you are using.

OFFLINE
Single-player needs no internet, and neither does this mod. The game's
own Steam check is untouched.

ONLINE CO-OP
Everyone must use this mod at the same frame rate, or set it to 30.
Otherwise the games will go out of step. Online co-op has not been
tested; split screen co-op has.

IF SOMETHING GOES WRONG
- Below your chosen rate at 4K: set grass distance to ORIGINAL or FAR,
  draw distance and object detail back to 100, turn supersampling off,
  then turn off SSAO, then shadows, then lower the resolution.
- Game speed or behavior looks wrong: set Frame rate to 30 and restart.
  That is the original timing.
- GRAPHICS OPTIONS is missing: press F10 for a panel with the same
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
