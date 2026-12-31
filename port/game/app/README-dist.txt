SM64DS DX for Mac -- an unofficial native port of Super Mario 64 DS
===================================================================

This is a fan-made port, not affiliated with or endorsed by Nintendo. The app contains no game
data: you need your own dump of the European Super Mario 64 DS cartridge (a .nds file). By
choosing it you confirm you own the game.

Needs: a Mac with Apple silicon (M1 or later), macOS 15 (Sequoia) or later.
Windows, Linux, iPhone, iPad and Android versions are coming soon.

Install
-------
1. Drag SM64DS DX to Applications.
2. First open: this build is not notarised by Apple, so macOS stops it the first time.
   Open SM64DS DX once and click Done when macOS says it can't check it. Then open
   System Settings > Privacy & Security, scroll down to "SM64DS DX was blocked", click
   Open Anyway and confirm with your password or Touch ID. After that it opens normally.
3. Choose your Super Mario 64 DS (Europe) .nds file when asked. The app checks it is the right
   dump and builds the game's data from it every start; nothing is copied anywhere.
4. Optional: install the HD Texture Pack (SM64DS-DX-HD-Pack-*.zip) and the HD Voice Pack
   (SM64DS-DX-HD-Voices-*.zip), separate downloads, when the app offers them, or later from the
   menu: Esc (or the controller's Home button) > Add-ons > Install pack. The voice pack is
   heard with Audio quality Enhanced or Cinematic.

Packs are kept in ~/Library/Application Support/SM64DS/packs/ -- Add-ons in the menu chooses,
installs and removes them.

Controls
--------
A controller (DualSense, DualShock 4, Xbox, Switch Pro) works out of the box, with the right
stick turning the camera. Keyboard: arrows = D-pad, X = A, Z = B, S = X, A = Y, Q / W = L / R,
Return = Start, Delete = Select; Esc opens the settings menu. Drag with the mouse to turn the
camera; on the map, the menus and the minigames the mouse is the touch screen.
Any button can be changed in the menu under Controls > Change buttons, and Controls > Sticks sets
each stick's dead zone, range and response. Each controller macOS can tell apart keeps its
own set-up (others share one for their kind), and so does the keyboard.

The minigames on a controller (Touchless mode): the D-pad moves a white halo to what you can
pick -- a game, a button, a card, a head -- and A picks it; on the minigame select Up / Down
change character and L / R turn the page. The slingshots, curling and Pinball: hold A, pull
with the stick, let go of A to fire. The snowball: tap A to roll it (faster taps, faster), the
stick or D-pad steers, down brakes. The Bounce games: A bounces the glowing Mario, the stick or
Left / Right sends him that way, B moves the glow to the next Mario. The Trampoline games work
the same way: A puts a trampoline under the glowing Mario, tilted the way the stick leans.
Mario's Slides: Left /
Right picks the gap, Up / Down (or the stick) the height, A draws the rung shown -- hold A and
press Up / Down to tilt it first; R held slides faster, and in the GO! version Down at the foot
reaches GO!. Hide and Boo Seek: either stick or the D-pad moves a torch ring; hold A and it
rubs wherever it goes. In the other games either stick also moves a pointer (R2 touches, L2
centres).
Paused, a Pad controls panel beside the rules shows each game's controls.

Some features need a recent Mac: ray-traced shadows, ambient occlusion and reflections need
ray-tracing support (fastest on M3 and later), and MetalFX upscaling needs MetalFX. The menu
greys out what your Mac cannot do and says why.

What's in it: see "What's in it.md". Credits: the sounds' are inside the app
(Contents/Resources/sounds/CREDITS.md); the texture pack's are in its CREDITS.md.
