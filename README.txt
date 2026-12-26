IRON BRIGADE REBORN 3.6.0
=========================

INSTALL
1. Open the folder that contains IronBrigade.exe.
2. Copy dinput8.dll, ibr_net.dll and the dxvk folder into it, next to
   IronBrigade.exe. (ibr_net.dll is only for online play: the world list,
   invite codes and P2P. The dxvk folder is for Vulkan.)
3. Start the game.

No game files are changed. To uninstall, delete dinput8.dll, ibr_net.dll
and the dxvk folder (and IronBrigadeReborn.ini, IronBrigadeReborn.log and
IronBrigade_d3d9.log, which are created).

UPDATES
- A few seconds after the game starts, the mod asks GitHub whether there
  is a newer version. If there is, the main menu offers it, once each time
  you start the game.
- YES downloads and installs it and starts the game again. Your settings
  and saves are kept. NO asks again next time. NEVER SHOW AGAIN turns the
  check off; to turn it back on: GRAPHICS OPTIONS > MORE OPTIONS > CHECK
  FOR UPDATES, or F10 > Updates.
- Nothing is downloaded or installed unless you choose YES. If anything
  goes wrong, the old files are put back.

WHERE THE OPTIONS ARE
Help & Options > Settings & Controls
- Invert Camera Y, Controller Vibration, Mouse Sensitivity, Controller
  Sensitivity, FOV, the remapping pages, GYRO AIMING, Audio Settings,
  Display Settings and GRAPHICS OPTIONS, all on one page.
- GYRO AIMING: gyro aiming (off, always on, while aiming), gyro
  sensitivity, gyro space, gyro calibration.
- FOV: the slider's right end is 120 degrees.
  Above the default 79 the reticle moves lower, and the guns still aim
  where it points. It moves as soon as you change the FOV, mid-mission
  too.
- CONTROLLER SENSITIVITY (under Mouse Sensitivity): how fast the right
  stick turns the camera, on the same scale as MOUSE SENSITIVITY (8.5 is
  the game's default). MOUSE SENSITIVITY now only sets the mouse.
- Invert Camera Y stays as you set it. (The game's tutorial used to turn it
  on if your first look was downwards.)
- Upload Error Reports is hidden to make room.
- Display Settings: subtitles, brightness, resolution, fullscreen,
  BORDERLESS WINDOW, VSync, shadows, SSAO, FXAA, TAA, TAA SHARPNESS,
  bloom on/off.
- GRAPHICS OPTIONS: frame rate, frame rate counter, supersampling,
  texture filter, shadow quality, shadow distance, draw distance, object
  detail, grass, grass distance, grass brightness, VULKAN (DXVK) on/off.
- GRAPHICS OPTIONS > MORE OPTIONS: fog, smoke and dust, bloom strength,
  depth of field, vignette, color grading, button icons, more pads on/off,
  HUD AT SCREEN EDGES, CHECK FOR UPDATES, and three one-click presets.
- Dragging a slider all the way to the right gives its maximum.
Motion blur, chromatic aberration and lens flares are not in this game
(the glow around muzzle flashes, fires and engines is part of those
effects, and Bloom has its own switch and strength).

BORDERLESS WINDOW
- The game fills the screen without a frame, so switching to other
  windows is instant. It runs at your desktop resolution.
- VSync on the Display Settings page works here too.
- Alt+Enter and the game's own Fullscreen setting switch between this and
  fullscreen. Turning Borderless off goes back to fullscreen.

VULKAN (DXVK) (GRAPHICS OPTIONS, ON BY DEFAULT)
- ON: the game draws through DXVK 3.2.1 (the dxvk folder), which turns
  its Direct3D 9 into Vulkan. Frames reach the screen in step with the
  monitor, so motion can look smoother.
- OFF: Windows' own Direct3D 9, as the game always used.
- A change takes effect when the game starts again (the row reads
  RESTART GAME until then). Also in F10 > Display.
- If Vulkan can't run (no dxvk folder, no Vulkan driver, or a graphics
  card too old for DXVK, which needs Vulkan 1.3), the game starts on
  Direct3D 9 by itself and F10 says why.
- Tested at 4K and 120 fps on a Radeon RX 9070 XT: without supersampling
  both held 120 fps; with 2X supersampling Vulkan ran at about 116, with
  4X at about 70 where Direct3D 9 held 120. With heavy supersampling,
  turn Vulkan off. In a borderless window Vulkan doesn't go above the
  monitor's refresh rate. Split screen with four players walking around the
  ship on Vulkan: player 1 (4X supersampling) about 60 fps, the others
  70 to 85.
- The Goldberg Steam emulator's overlay (in some builds of its
  steam_api.dll) crashes the game under DXVK. While Vulkan is on the mod
  turns it off with steam_settings\disable_overlay.txt, and removes that
  file when Vulkan is turned off.
- DXVK writes IronBrigade_d3d9.log next to the game. Don't also put a
  d3d9.dll next to IronBrigade.exe: the mod loads DXVK itself.

SUPERSAMPLING
- The game's own anti-aliasing: it draws the picture larger and scales it
  down. 2X draws twice the pixels, 4X four times.
- Very clean edges, but heavy: at 4K, 4X means drawing an 8K picture.
  At 1080p or 1440p it is affordable on most recent graphics cards.
- Changes apply right away (the screen goes black for a moment).
- The -ssaa2x and -ssaa4x launch options still work while it is OFF.

TAA (DISPLAY SETTINGS, OFF BY DEFAULT)
- Temporal anti-aliasing: each frame is drawn from a camera nudged by
  less than a pixel and blended with the frames before it, so edges and
  thin things (grass, railings, wires) stop crawling and shimmering.
- Moving things don't leave trails: each pixel is followed back to where
  it was a frame ago, and only colors its neighbours could have had are
  blended in. After a camera cut it starts over.
- Works alone or with FXAA and supersampling, in any mix. With
  supersampling it blends after the picture is scaled down to your
  screen's size.
- It can make the picture a little softer. The HUD and menus are not
  affected. At 4K with 4X supersampling the game still ran at 120 fps
  with TAA on.
- TAA SHARPNESS (0 to 100, 50 to begin with): sharpens the TAA picture
  again, more where it is soft and less where edges already stand out.
  0 leaves it as TAA makes it.

THE SLIDERS (100 = the game's original)
- Draw distance: higher keeps smaller objects visible further away.
- Object detail: higher keeps full-detail models and materials further away.
  At the maximum (400), every model is drawn in full at any distance.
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

GRASS BRIGHTNESS (GRAPHICS OPTIONS, UNDER GRASS DISTANCE)
- The game lights its grass without shadows, so on sunny maps it is much
  brighter than the ground it grows from. The mod draws it at 50% by
  default; 100% is the game's own brightness (ORIGINAL LOOK sets 100%).
  Also in the F10 panel.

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

ULTRAWIDE (21:9, 32:9)
- Menus and the HUD are shown whole, never cut off at the top and bottom.
- The HUD's corner pieces (weapons, health, emplacements, rank, pilots,
  text chat) sit at the screen's edges. GRAPHICS OPTIONS > MORE OPTIONS >
  HUD AT SCREEN EDGES off keeps them in the middle 16:9 part instead.
- The 3D picture is never stretched: a wider screen shows more of the
  world at the sides.
- Menus stay in the middle at 16:9. Markers over the world line up across
  the whole width.

FIRST LAUNCH
- Display Settings > Resolution: pick 3840x2160 with the highest Hz listed.
  At 60 Hz you can only see 60 frames, whatever the game runs at.
  If 120 Hz is missing, first set it in Windows:
  Settings > System > Display > Advanced display.
- Frame rate is 120 to begin with. A new rate needs a game restart.

CONTROLLERS
- Works with Xbox 360 / One / Series, PlayStation 5 / PS5 Edge / PS4 / PS3,
  Switch Pro and Joy-Cons, Switch 2 pads (by USB), GameCube, Wii U Pro,
  Steam Controller, and most other pads (8BitDo, Flydigi, Stadia, Luna,
  generic USB pads). Cable or Bluetooth. Plug in or swap any time.
  The controller library SDL 3.4 is built into dinput8.dll.
- PlayStation 3 pads need a driver on Windows (Sony's, or DsHidMini).
  GameCube adapters need the WinUSB driver (Zadig), as for Dolphin.
- Every connected controller acts as player 1: just pick one up.
- Vibration works on every pad that has it.
- Nintendo pads: the buttons work as labelled (A confirms, B goes back).
- A pad whose buttons come out wrong: add a line for it to a file named
  gamecontrollerdb.txt next to IronBrigade.exe (SDL's format; the
  "SDL2 Gamepad Tool" can make one). Pads without any button map get the
  most common layout.
- Steam Input or DS4Windows can stay on. If they are on and you want
  PlayStation icons, set BUTTON ICONS to PLAYSTATION.
- MORE PADS OFF leaves only the game's own Xbox controller support.

GYRO AIMING
Settings & Controls > GYRO AIMING, or the F10 panel. Off until you turn
it on. For any controller SDL reads a gyro from: DualSense, DualShock 4,
Switch Pro, Joy-Cons, Steam Deck and others.
- The gyro turns the camera directly, like a mouse. Sensitivity 1.00 turns
  the camera as far as the controller turned (real world sensitivity).
- ALWAYS ON, or only WHILE AIMING: while the left trigger is held, or while
  you look through a sniper cannon's scope. In this game the left trigger
  fires the left arm's weapons.
- Zooming in (a narrower view) lowers the sensitivity in proportion.
- PLAYER SPACE (the default) works however the controller is held. WORLD
  SPACE, LOCAL YAW and LOCAL ROLL are there too.
- Calibration is automatic while the controller rests. If the camera
  drifts, put the controller down and choose GYRO CALIBRATION > CALIBRATE
  NOW.
- Split screen: every player's gyro turns their own camera.
- Steam Input passes a controller on as an Xbox pad without a gyro: turn it
  off for the game (Properties > Controller). On SteamOS the Steam Deck's
  own controls normally only reach the game through Steam Input; use
  Steam's own gyro-to-mouse there.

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
own Steam check is untouched. Online play uses the internet only when
you host or join a game.

ONLINE CO-OP
Players host games themselves: no server to rent. F10 > ONLINE >
NETWORK picks how (saved as NetworkMode in IronBrigadeReborn.ini):
- INTERNET (default): a listen server. The host's game is the server
  everyone connects to. The router is asked to open port 28650 (UPnP);
  if it can't, players connect through P2P instead.
- P2P: no router ports needed. Players connect through both routers, or
  through a relay behind strict firewalls.
- YOUR NETWORK (LAN): only players on your own network.
- STEAM: the game's own Steam co-op, as it always was.
Hosting: go to the ship. In F10 > Online, tick PUBLIC to be on the world
list (on YOUR NETWORK: your network's list), or press LET OTHER PLAYERS
JOIN for an invite-only game. Both give an 8-letter invite code
(ABCD-EFGH) to share, and your address on your network.
Joining: from your own ship, F10 > Online: type the invite code or an
address (192.168.1.20, or 203.0.113.5:28650) and press JOIN, or press
FIND GAMES for the world list and your network's games. Then it is the
game's own co-op: the host picks the mission, everyone readies up.
- Everyone needs this mod (3.5.3 or later). Each player keeps their own
  frame rate and screen size: with other players in a game, every game
  updates 60 times a second, and a higher frame rate still shows, with
  smoothed frames in between. On the STEAM setting, everyone still needs
  the same frame rate.
- The world list and invite codes go through public Nostr relays, P2P
  through iroh (and its public relays when no direct path is found).
- WINDOWS FIREWALL: when Windows asks about Iron Brigade, choose Allow
  (Private and Public). If Cancel was pressed before, Windows blocks
  players from reaching a game you host; F10 > Online says so. Fix:
  Windows Security > Firewall & network protection > Allow an app
  through firewall > Change settings, tick Private and Public for the
  ironbrigade.exe in your game folder. Until then, players can still
  join you through P2P.
- STEAM EMULATORS: a copy of the game running the Goldberg Steam
  emulator's steam_api.dll can only reach your own network unless
  steam_settings\disable_lan_only.txt is next to it. F10 > Online has an
  ALLOW INTERNET button that creates it; restart the game afterwards.
- Online play is off while split screen is on. Steam overlay invites only
  work on the STEAM setting; elsewhere, share the invite code.
- Tested with two copies of the game on one PC (by address, by invite
  code through P2P, from the world list and the network list, and a
  mission played together); not yet between two PCs over the internet.

SOUND
- If Windows has the game's left and right channels at nothing (the
  Volume Mixer still shows 100% then, and the game is silent), the mod
  turns them back up when the game starts.
- The game's sound follows the Windows default sound device, and picks
  itself back up within about a second when the device is reset or comes
  back (a monitor's or TV's HDMI/DisplayPort sound when the screen
  changes mode or wakes, a headset plugged in, a change in the Windows
  sound settings). Before 3.5.5 the game stayed silent for the rest of
  the run when that happened.
- F10 > Sound shows the device the game is playing on.

IF SOMETHING GOES WRONG
- No sound: look at F10 > Sound for the device the game plays on (the
  Windows default device), and check the game's own volumes in Help &
  Options > Settings & Controls > Audio Settings. IronBrigadeReborn.log
  has lines starting with "Sound:", including the game's channel volumes
  in Windows.
- The mouse doesn't turn the camera: click into the game once. (Before
  3.5.0 it stayed dead all session if the game started behind another
  window.)
- The game closes at startup, or won't start: turn VULKAN (DXVK) off
  (or set Vulkan=0 in IronBrigadeReborn.ini) and try again.
- Below your chosen rate at 4K: with 4X supersampling turn VULKAN (DXVK)
  off first. Then set grass distance to ORIGINAL or FAR,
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
Iron Brigade Reborn is MIT licensed (LICENSE). SDL 3 and the SDL Game
Controller DB are used under the zlib licence, Dear ImGui and
GamepadMotionHelpers under MIT, and libusb under the LGPL 2.1 (or later).
dxvk\d3d9.dll is DXVK 3.2.1, unmodified, under the zlib/libpng licence.
ibr_net.dll is built from iroh, tokio, rustls and other Rust crates, each
under its own licence (THIRD-PARTY-NOTICES.txt lists them all).
