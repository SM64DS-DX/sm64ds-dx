# Contributing to SM64DS DX

Thanks for wanting to help. Bug reports, ideas and fixes are all welcome.

## Reporting a bug

Open an issue and include:

- what happened, and what you expected;
- how to make it happen (the course, mode and what you did);
- your Mac (model and macOS version) and the SM64DS DX version (shown in the .dmg's name);
- whether the HD Texture Pack or HD Voice Pack are on, and any settings you've changed;
- a screenshot or a short video if it's something you can see.

## Code

- Keep the game's own sources in `src/` as the decompilation has them. Port changes go under `port/`.
- New features go in the shared code (`port/game/app/core/`), with anything system-specific behind the
  platform layer, so every platform gets them. See [ARCHITECTURE.md](port/docs/ARCHITECTURE.md).
- New features get a setting, and the DS's own behaviour stays available.
- Describe what you tested in the pull request. [TESTING.md](port/docs/TESTING.md) has the checks.

## Please don't

- attach or commit anything from the cartridge: no .nds files, extracted textures, models, music, sounds or
  text, and no screenshots or recordings of copyrighted material beyond what shows a bug;
- send changes to the decompilation itself here: those go to the
  [Super Mario 64 DS decompilation](https://github.com/tangosdev/sm64ds-decomp) (its guides are in
  [docs/decomp](docs/decomp/README.md)).
