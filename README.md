<p align="center"><img src="docs/logo.png" alt="SM64DS DX" width="600"></p>

# SM64DS DX

An unofficial fan port of Super Mario 64 DS, for the Mac now, with Windows, Linux, iPhone, iPad and Android
versions coming soon.

SM64DS DX runs Super Mario 64 DS natively, in widescreen, at a high resolution and up to 120 frames a second.
It's built on the [Super Mario 64 DS decompilation](https://github.com/tangosdev/sm64ds-decomp), so it's the
real game running as an app rather than an emulator, with a lot of new things added on top. You can play it
exactly as it was on the DS, or turn on as much of the modern stuff as you like.

<p align="center">
  <a href="https://youtu.be/laqsxpXNtDM"><img src="docs/screenshots/trailer.jpg" alt="Watch the SM64DS DX trailer on YouTube" width="720"></a><br>
  <b><a href="https://youtu.be/laqsxpXNtDM">Watch the trailer</a></b> (1 min 36 s, on YouTube)
</p>

> [!IMPORTANT]
> **No Nintendo game data is included.** This repository and the app contain none of the game's data: no
> graphics, models, music, sounds or text from the cartridge. To play, you need your own dump of the European
> Super Mario 64 DS cartridge (a .nds file). The app checks it's the right one and reads the game's data from
> it each time it starts, in memory only. Nothing from it is copied, saved or shared. (The screenshots on this
> page are pictures of the game running.)

> [!TIP]
> **Recommended: get the two free add-ons.**
> The game runs without them, but they're how it's meant to be seen and heard, and every screenshot here uses
> them.
> - **[SM64DS DX HD Texture Pack](https://github.com/SM64DS-DX/sm64ds-dx-hd-texture-pack)** redraws the game's textures, menus, lettering and minigames at high
>   resolution, staying true to the DS look. Download it from
>   [GitHub](https://github.com/SM64DS-DX/sm64ds-dx-hd-texture-pack/releases/latest) (quicker) or
>   [GameBanana](https://gamebanana.com/mods/766992).
> - **[SM64DS DX HD Voice Pack](https://gamebanana.com/sounds/97629)** rebuilds every character's voice clip at full quality, so the voices are no
>   longer muffled. It's on GameBanana.
>
> They're kept separate from the app so it stays free of anything derived from Nintendo's art. The app offers
> to install them the first time it starts, or any time from the menu (Esc or Home, then Add-ons).

## Play it your way

Everything is a choice in the settings menu, from the DS as it was to a fully modern game.

At one end, **Play as on the DS** gives you the original: the DS's screens, its camera and movement, its
frame rate and its sound. At the other, you get a widescreen view (ultra-wide monitors too), high-resolution
3D, 60 or 120 fps, a modern camera on the right stick, N64 or modern 3D movement, ray-traced lighting, 3D
sound and more. Anywhere in between is fine too: each feature has its own switch, and the menu tells you what
each one does.

![The settings menu](docs/screenshots/settings_graphics.jpg)

## Highlights

The full list is in [What's in it](port/public/WHATS_IN_IT.md).

**One screen, no touch needed.** Touchless mode puts the whole game on one screen and makes everything
playable with a controller: the menus, star select, pause, the map and every minigame. You can still have
both screens if you'd rather, stacked, side by side, or with the map in a corner.

**Co-op adventure for up to four players.** Friends drop in with Start on another controller and drop out
whenever they like. Each player has their own part of the screen, side by side or above and below for two.
If you'd rather, an option lets you share one picture while you're close together. Everyone keeps their own
character and lives, and a star any player grabs counts for the team.

![Two-player co-op, side by side](docs/screenshots/coop_2p.jpg)

**A brand new VS Battle mode.** Fight it out on nine courses with lives and knock-outs, picking up classic
Mario weapons from ? blocks: Bob-omb cannons, homing Bullet Bill launchers and Yoshi's eggs, with ammo
cards to collect, and a medley of famous Mario tunes to fight to, put together from your own copy of the game.

![Four-player VS Battle on Battle Fort](docs/screenshots/vs_battle_busy.jpg)

**More VS courses and better VS stars.** As well as the DS's four VS courses, you can play VS on Bob-omb
Battlefield, the castle courtyard, Whomp's Fortress, Bowser's arena and Hazy Maze Cave's big cavern. Stars
turn up at many more spots, keep coming until time's up, and the last one is a Super Star worth three. VS
works in split screen for up to four players, or on your own for practice.

**The minigames, rebuilt.** Every minigame plays with a controller. The flat sprites of Mario, Luigi, Wario,
Yoshi, the Toads, Boos and the rest are replaced by real 3D characters, using the same 3D models as the main
game and moving with its own animations. With the HD pack, every card, board and background is redrawn too.

![Bob-omb Squad in Touchless mode, both screens stacked](docs/screenshots/minigame.jpg)

**Modern graphics, all optional.** Ray-traced shadows, ambient occlusion and reflections on Macs that
support them, MetalFX upscaling, rim lighting, depth of field, colour grading by level, light shafts, eye
adaptation, motion blur, smoother joints on the characters, and a silhouette when you're behind a wall.

![Ray-traced reflections and shadows in the castle lobby](docs/screenshots/raytraced_indoor.jpg)

**A livelier world.** Grass and flowers that part as you run through them, footprints in sand and snow,
sparkles and dust, and weather and ambience for each level.

![Grass, flowers and butterflies on Bob-omb Battlefield](docs/screenshots/bob_play.jpg)
![The storm at Big Boo's Haunt](docs/screenshots/storm.jpg)
![Kelp, light shafts and haze in Jolly Roger Bay](docs/screenshots/underwater.jpg)

**Widescreen to ultra-wide.** The 3D fills a 16:9 screen, and on 21:9 and 32:9 monitors it fills those too,
so you see more to each side. MacBook and 16:10 screens are filled as well, and nothing is ever stretched. Split screen picks the best layout for the shape of your
screen, up to four players side by side.

**Sound you can feel.** The game's own music and effects through a rebuilt sound driver, placed in 3D
around you, heard round corners, with reverb that follows the room you're in, ambient sound for each level,
and the HD Voice Pack if you want it.

**Controls the way you like them.** Any recent controller works straight away, with rumble, a right-stick
camera, first-person look, and three ways to move: DS, N64 or modern 3D, each with its own feel for every
character. You can change any button and set each stick's dead zone, range and response with a live
tester. Each controller macOS can tell apart keeps its own set-up, and so does the keyboard.

**Smooth and quick.** 60 fps with in-between frames drawn smoothly, native 60 and 120 fps modes, a DS-exact
mode that keeps the game's rules exactly as on the DS, and the work spread across every core.

**Your language.** English, French, German, Italian and Spanish (the European cartridge's five), or your Mac's
own.

## Other platforms

Windows, Linux, iPhone, iPad and Android versions are coming soon. The game and almost everything around it is
shared code, with only a thin layer specific to each system, so each new platform is mostly that layer.

## What you need (Mac)

- A Mac with Apple silicon (M1 or later) on macOS 15 Sequoia or later.
- Your own dump of the European Super Mario 64 DS cartridge (.nds).

Ray-traced effects need a Mac that supports them and are quickest on M3 and later. The settings menu greys
out anything your Mac can't do and tells you why.

## Installing

Download the .dmg from [Releases](../../releases) and drag SM64DS DX to Applications. The app isn't notarised
by Apple, so macOS stops it the first time: open it once and click Done, then go to System Settings → Privacy &
Security, scroll down to "SM64DS DX was blocked" and click Open Anyway. After that it opens normally. It'll ask
for your .nds file, check it's the right one, and then offer to install the add-ons. I'd recommend downloading both before
you start. You can add or remove them later from the menu (Esc, or Home on a controller, then Add-ons).

## Controls

Any recent controller works straight away (DualSense, DualShock 4, Xbox, Switch Pro). On a keyboard, the
arrows are the D-pad, X and Z are A and B, S and A are X and Y, Q and W are L and R, Return is Start, and Esc
opens the settings menu. Drag with the mouse to turn the camera; on the map, the menus and the minigames it's
the touch screen. Everything except the D-pad and the menu keys can be
changed under Controls → Change buttons. The full list is in the README inside the .dmg.

## Building it yourself

You'll need a Mac with Apple silicon and:

- Xcode, with its Metal toolchain (`xcodebuild -downloadComponent MetalToolchain`)
- From [Homebrew](https://brew.sh): `cmake ninja llvm lld wabt binaryen wasmtime wasi-libc wasi-runtimes`
- [Slang](https://github.com/shader-slang/slang/releases) 2026.22.1 (macOS aarch64), unpacked into
  `build/tools/slang-2026.22.1`
- Python 3 with [ndspy](https://pypi.org/project/ndspy/), in a virtual environment beside this folder, where the build
  looks for it: `python3 -m venv ../.venv && ../.venv/bin/pip install ndspy`
- Your own European .nds

```sh
SM64DS_ROM=/path/to/your.nds port/game/app/build.sh
```

That builds the game code to WebAssembly, recompiles it to C with wasm2c, and builds the app around it in
`build/game/SM64DS.app`. The build reads your .nds to learn where the game's data goes. A development build
also keeps the data's bytes; `port/game/app/package.sh` makes the shareable version, which leaves them out
(the app fills them in from the player's own .nds at start) and checks that none are left. It also needs the
packs' textures and the rain and thunder recordings, which aren't in this repository, so an app you build
yourself plays without those recordings.

How the port is put together: [ARCHITECTURE.md](port/docs/ARCHITECTURE.md), and
[ADDING_A_PLATFORM.md](port/docs/ADDING_A_PLATFORM.md) for a new system.

## Thanks

This port stands on the [Super Mario 64 DS decompilation](https://github.com/tangosdev/sm64ds-decomp) and
everyone who worked on it, listed in [CREDITS.md](CREDITS.md). The decompilation's own README and guides are in
[docs/decomp](docs/decomp/README.md). The bundled rain and thunder sounds are from Pixabay and are credited
inside the app. The texture and voice packs have their own credits on their GameBanana pages. Third-party code
and its licences are listed in [THIRD_PARTY_NOTICES.md](port/game/app/THIRD_PARTY_NOTICES.md).

**Testers.** These players sent in reports that got things fixed:

- **celerex-celery**: caps floating in Shifting Sand Land, the pause menu sticking in mid-air, and speed logs from Windows
- **pxpxei**: run after run on a Steam Deck, with logs, which is how the Linux version is getting faster
- **sheevaaziz12**: the first Windows reports, from an ASUS ROG Ally
- **ZEROstig**: a full video playthrough that turned up kelp growing on dry land, a blue coin switch that never stopped ticking, a slide camera that couldn't keep up, and plain-looking stars

Found something? [Open an issue](https://github.com/SM64DS-DX/sm64ds-dx/issues) and say what you were doing. A screenshot and the log file help a lot.

## AI usage

I want to be upfront about this. AI tools were used throughout the project, always directed, checked and
play-tested by me.

**Code.** Much of the port's code was written with AI coding assistants, mainly Anthropic's Claude, with
reviews from OpenAI's Codex. I set what to build, tested every change in the game, and decided what went in.

**Logo.** The SM64DS DX logo was drawn as vector art by Claude to my direction, using the port's own redraw
of the game's font.

**HD Texture Pack.** Many of the pictures were made with ChatGPT image generation, most of them enlarged with the
Upscayl AI upscaler, then fitted and recoloured to the DS textures. Many others, and much of the lettering and
menus, were drawn from the DS's own pixels by scripts Claude wrote to my direction.

**HD Voice Pack.** The voice clips were rebuilt from the game's own recordings with AudioSR, an AI audio
super-resolution model run locally. No voices were generated or cloned.

**The decompilation.** The game's code comes from the Super Mario 64 DS decompilation, a separate project. Its own
guide says most functions were matched by automatic templates, and the harder ones with AI assistance.

**Not AI.** The game's graphics, music and other data come from your own cartridge.

Each pack's GameBanana page says what was AI-assisted. The texture pack's CREDITS.md and credits.json go into
detail.

## Licence

SM64DS DX's code is released under the MIT License, the same as the decompilation it's built on: see
[LICENSE](LICENSE). It covers the code only and grants no rights to anything of Nintendo's. The HD packs are
separate downloads with their own terms and credits. The texture pack can be changed and built on for free, with
credit: see REUSE.md inside it. To make a pack of your own, see [Texture packs: the format](port/docs/TEXTURE_PACKS.md).

---

Super Mario 64 DS and all its characters belong to Nintendo. This project isn't affiliated with or endorsed by
Nintendo. Please support the official releases.
