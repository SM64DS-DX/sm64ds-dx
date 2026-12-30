# Adding a platform: the checklist

Everything a new platform (iOS/iPadOS, Windows, Linux, Android...) has to provide or change, in one place.
[ARCHITECTURE.md](ARCHITECTURE.md) explains how the parts fit together.

The easiest order is iOS and iPadOS first (they keep the Metal renderer), then Windows and Linux together (SDL3 and
Vulkan), then Android (the same, plus storage access and touch).

**Keep it current.** Whenever a change adds something a platform must supply (a new `plat::` call, a renderer
texture or pass, a Mac-only file, a new OS call in shared code), add a line here in the same commit. Tick nothing
here: each platform copies the list into its own plan and ticks it there.

What is already shared and needs nothing: the game (src/, the guest, wasm2c output), port/ntr, port/hal,
port/game/rt/*, game_rt.cpp, and the app's core/ (apart from the items under C below).

## A. The platform layer: `port/game/app/platform/platform.h` (`namespace plat`)

The Mac's versions are in `platform/apple/`. Every function below needs an implementation.

- [ ] **Clock** (`Clock::now`; clock.mm): a steady seconds clock. Test runs swap in their own through `set_clock`.
- [ ] **Tasks** (tasks.mm, libdispatch on the Mac): `parallel_for`, `start`/`Join`, `serial` queues and `post_main`,
      with the priorities. Test runs swap in their own through `set_tasks`.
- [ ] **Sound out** (audio_out.mm, AVAudioEngine): `start_audio_out`, `AudioOut` (spatial/headphones, the quality EQ,
      volume, `place`/`occlude` for the 22 placed sounds, `set_reverb` with the presets, `render_offline` for --wav).
      - No AVAudioEnvironmentNode elsewhere: use the core's own panner (the --wav path) or an HRTF library.
      - Reverb presets copy Apple's AVAudioUnitReverb: match them by ear or measurement, and note it.
- [ ] **Sound files and folders**: `decode_sound` (MP3s etc., AVAudioFile today), `list_dir`.
- [ ] **Folders, preferences, files** (files.mm):
      - `app_data_dir` (Mac: ~/Library/Application Support/SM64DS; Windows %APPDATA%; Linux ~/.local/share;
        Android app storage) and `resources_dir`;
      - `pref`/`set_pref`/`pref_int`/`set_pref_int` (NSUserDefaults today);
      - `system_language`, `set_env`, `env_vars` (the process's environment, which core/game/wasi_shim.cpp hands
        the game: POSIX `environ`, Windows `_environ`), `is_dir`, `make_dirs`, `remove_path`, `copy_path`, `move_path`;
      - `trash_path`: to the recycle bin where there is one;
      - `unzip`, `process_id`.
- [ ] **Images** (images.mm): `load_image_premultiplied`, `load_png_raw`, `write_png_rgb`/`rgba`, `file_mtime`.
- [ ] **What the machine can do** (caps.mm): `machine_caps`. It drives the menu's quality notes and run-time
      choices. Per the "other machines" rule, adapt at run time and never tune to one machine.
- [ ] **Canvas** (canvas.mm, CoreGraphics): the menu's 2D drawing: round rects, copy-fill, text measure/draw/box.
      Text must look the same size and weight, with the same fonts (or bundled ones).
- [ ] **FFT** (fft.mm, vDSP): `make_fft`, `forward`/`inverse`/`mul_add`. Its results are part of the golden sound,
      so a different FFT is a behaviour change: re-record that platform's golden sound references (see F).
- [ ] **Game controllers** (input_gc.mm, GameController):
      - `pads`, `current_pad`, `pad_live`/`gamepad`/`listed`, `pad_state`;
      - `pad_vendor`/`kind`, `pad_set_light`;
      - `pad_symbol`: button glyphs. The hints use SF Symbols names on the Mac; elsewhere draw or bundle glyphs;
      - `pad_button_names`, `pad_has_gyro`/`pad_rotation`;
      - `pad_claim_home`, `pad_rumble`: the 15 rumble patterns (the Mac's: platform/apple/rumble.mm, CoreHaptics).
        Windows and Linux: SDL rumble (low/high motors, so map each pattern); iOS: reuse;
      - the raw HID calls `hid_start`/`hid_buttons`: feed the reports to platform/nintendo_reports.h, which tells several pads apart.
      SDL3 covers most of this on Windows, Linux and Android.
- [ ] **Window and app shell** (mac_app.mm, mac_main.mm): the run loop, the window, fullscreen, high-DPI scale,
      keyboard, mouse/stylus as the DS touch screen, hiding the cursor, quitting, the ROM picker dialog, the
      menu bar or its equivalent. Wrap every word the shell shows in `i18n::tr` (the Mac uses `L("...")` in
      mac_app.h), and add each new English string's row to core/ui/i18n_strings.inc.
- [ ] **Touch devices** (iOS, Android): touch as the DS touch screen, on-screen controls, and storage access for the
      ROM and packs (Android).

## B. The renderer: `port/game/app/renderer/`

The Mac's is Metal (`renderer/metal/*.mm`). Windows, Linux and Android need Vulkan (`renderer/vulkan`); iOS keeps
Metal whole.

- [ ] **The `Renderer` interface** (renderer.h): `upload`, `shot` (PNG of the picture: the golden test needs it
      byte-exact), `line_step` (co-op's moving split line), `wait`.
- [ ] **Shaders:** the Slang sources in renderer/shaders/ compile to SPIR-V for Vulkan. Two
      kernels stay Metal-only and need a port or a fallback: `pn_patch.metal` and `post_rt.metal` (ray-traced
      post effects; Slang was 1.45-1.7x slower there).
- [ ] **Every pass the Metal renderer draws**, each with the same inputs and bindings: the 3D passes, world effects,
      the 2D compose (with turned sprites at t14, minigame figures at t15, 2D effects at t16/t19/t20), splits, UI,
      readback, and post (effects chain, shadow map, ray tracing / AO).
      Section G has the detailed bindings for:
      - turned sprites;
      - 3D minigame figures (renderer/metal/mg3d.mm + figure.mm);
      - screen pictures and round models (upload_triangles.mm, ahead of `scene::BuildIn`);
      - 2D effects (compose.mm `bloom2D`).
- [ ] **Apple-only features:** each needs a substitute or a menu note that it's unavailable:
      - MetalFX upscaling (FSR or DLSS elsewhere, or off);
      - Metal ray tracing for shadows, AO and reflections (Vulkan ray query, or the screen-space AO and shadow-map
        modes);
      - MPS Gaussian blur.
- [ ] **Shader libraries in the binary**: the Mac links .metallib files into __TEXT sections (shader_lib.mm);
      decide how SPIR-V ships.

## C. Mac code outside platform/ (move behind plat:: or into platform/<os> first)

- [ ] **renderer/metal/vs_pictures.mm** (~2,000 lines, CoreGraphics + a little AppKit into Metal textures): the VS and
      co-op boards and every VS / minigame screen picture, drawn from core/ui/vs_board's state. A new renderer draws
      the same pictures (or they move onto the Canvas interface, A, and the renderer uploads them).
- [ ] **core/session/netlink.cpp** (the VS LAN link): BSD sockets, getifaddrs and multicast beacons. Windows needs
      Winsock (WSAStartup, closesocket, ioctlsocket, GetAdaptersAddresses in place of getifaddrs).
- [ ] **wasm_rt_macos_fix.h** (still at the app's top: the guest library's forced include): the wasm2c runtime's
      bounds-check signal handling, Apple-specific. Windows needs vectored exception handling, or switch the runtime
      to explicit bounds checks; Linux uses POSIX signals.
- [ ] **Direct `setenv` calls** in shared code (switches passed to the game) must go through `plat::set_env`
      (some only when unset): core/app/options.cpp:69-72, core/input/replay.cpp:105, core/game/step.cpp:44.
- [ ] **ntr/io.cpp:117** `mmap` at a fixed address for the DS memory map. Windows needs VirtualAlloc; check that the
      address is free on each OS.
- [ ] **"this Mac" in shared text**: menu.cpp:149, settings.h/.cpp (split-quality note), and in i18n_strings.inc
      the split-quality and MetalFX notes. They should name the platform (or say "this computer"), in every
      language.
- [ ] **Language**: `plat::system_language` sources: Linux LANGUAGE/LC_ALL/LC_MESSAGES/LANG; Windows
      GetUserDefaultLocaleName; Android Locale.getDefault; iOS as the Mac.
- [ ] Search again before starting, for anything added since:
      `grep -rn -E "__APPLE__|_NSGetEnviron|setenv\(|dispatch_|mach_|<sys/socket|sigaction|mmap\(|NSUser|CF[A-Z]" port/game/app/core port/game port/ntr port/hal`
      and `grep -rn -i "this mac" port/game/app/core`.

## D. Build

- [ ] **CMake for the new target**: the app's CMakeLists.txt is AppKit + Metal today (renderer sources, the
      metallib steps, SM64DS_METAL_STD). Add the platform's sources and shader steps without changing the Mac's.
- [ ] **The guest build** (wasm32 + wasm2c) is the same everywhere. Check the compilers give byte-identical game
      behaviour: compare golden against the Mac's (see F).
- [ ] **Compilers**: clang on every platform is easiest. MSVC needs the wasm2c output, the Objective-C-free
      sources and `__attribute__` uses checked.

## E. Packaging and distribution (port/game/app/package.sh is the Mac's)

- [ ] **The app package**: the Mac makes an ad-hoc-signed arm64 .dmg with an Applications link and Info.plist.
      Windows: zip or installer (unsigned SmartScreen warning, or signing). Linux: AppImage or tarball.
      iOS/Android: their stores' or sideload rules.
- [ ] **No Nintendo data in the package**: the ROM fills it at first launch. Keep that on
      every platform.
- [ ] **The add-ons**: the HD Texture Pack and HD Voice Pack zips are platform-neutral; check the Add-ons menu's
      paths and unzip on each platform. Every list file the pack needs must go in: package.sh copies the jsons the
      port reads from the pack and every file they name, and stops if one is missing.
- [ ] **Bundled sounds** (the Pixabay ambience) and their credits ship the same way.

## F. Testing on the new platform

- [ ] **Golden references**: golden.py, golden_extra.py, golden_areas.py and the sweep (sweep.py) run the binary
      in batch. Run them on the new platform against the Mac's references first. Differences that come only from
      the platform's FFT, audio or GPU rounding get that platform's own reference set, recorded and repeated twice
      identical (SM64DS_AUDIO_SYNC, ACOUSTICS_SYNC, dyn_res off).
- [ ] **The game itself must match the Mac exactly**: the guest's triangles (SM64DS_TRI_DUMP), traces and saves.
      A difference there is a bug, not a platform reference. Watch for the known layout-sensitive model pose.
- [ ] **VS LAN between platforms**: lockstep needs identical game state. Test a Mac against the new platform, and
      keep the build versions equal.
- [ ] **Live checks**: controllers (each brand: glyphs, rumble, gyro, Home), fullscreen and high-DPI, sound
      (spatial and headphones), every Display option's fallback, and performance on a low-end machine.

### Testing Windows without a Windows machine

- [ ] **CI builds and tests on every change**: GitHub Actions has Windows (and Linux) machines. Build there, then
      run a small golden subset in batch on a software GPU: lavapipe for Vulkan (WARP if Direct3D is ever used).
      Slow, but it proves the game builds, boots and draws the same frames. Free for a public repo; a private one
      has a monthly allowance, and Windows minutes count double.
- [ ] **A Windows VM on the Mac for hands-on play**: Windows 11 for ARM in Parallels or UTM. Use it for menus,
      saves, file paths, the Add-ons menu and controllers passed through over USB. It runs x64 builds too. Its
      speed and graphics go through a translation layer, so don't judge performance there.
- [ ] **Quick smoke runs**: CrossOver/Wine on the Mac can start the .exe without a whole VM.
- [ ] **Real hardware before release**: speed, rumble, odd GPU drivers and low-end machines need real PCs. Use a
      few testers with a test build, or rent a cloud Windows machine with a GPU by the hour.
- [ ] **One renderer for Windows and Linux** (section B: Vulkan) keeps this cheap: Linux CI then tests the same
      renderer, and the Slang shaders already compile to SPIR-V.

## G. Bindings a renderer needs for particular features

- The 2D compose's turned sprites drawn whole: a renderer's `scene::TilePut` keeps one more texture a
  screen, `TileTex::aobj` (`scene::kObjCols` x 128, RGBA16 unsigned), and binds it with the other 2D compose textures
  at t14 (`objt` in `c2d_common.slang`). Everything else is shared: ntr/ppu2.cpp (the reach entries),
  core/scene/tiles_turned.cpp (which sprites, their tile tables), lib/twod_common.slang (`obj_art`).
- A minigame figure in real-time 3D (Display -> Minigame characters in 3D): a renderer draws
  `Tiles2D::figures` (core/scene/mg_figures: the posed triangles in the screen's DS pixels, the materials' RGBA8 textures
  and wrap flags) through its own game 3D pass -- a second renderer per screen fed them (scene::figure_tris) as the
  DS's 3D chip hands the game's over -- into a picture whose alpha is coverage, and binds it at t15 (`fig` in
  `c2d_common.slang`) with its box in `C2DParams::fig`. The Mac's: renderer/metal/mg3d.mm (a simple fallback,
  `figure_vs` / `figure_fs` into a 4x multisampled picture of the box, renderer/metal/figure.mm, SM64DS_MG_FLAT). Everything else is shared: the ROM and model reading (core/scene/models), the pose and the
  layer entries (mg_figures, tiles2d), the compose's use of it (lib/twod_common.slang `layer_art`).
- Screen pictures and round models (Roulette's top screen): before the scene build, a renderer passes its
  triangles through `scene::round_models` (core/scene/round_models: an N-sided wheel's sector pieces cut finer and
  rounded) and, for `scene::screen_picture_for` matches (core/scene/screen_pictures: a texture sliver stretched over the
  screen), loads the picture as a texture of its own, appends it to the frame's texture tables (key, size, material,
  a HiresTex standing in) and points those triangles at it (`screen_picture_map`). The Mac's: renderer/metal/
  upload_triangles.mm ahead of `scene::BuildIn`; the matching, UVs and rounding are shared.
- The 2D effects (Debug -> 2D effects, FX2D.md): a renderer draws the compose's effects builds
  (`c2d_base_fx_fs` / `c2d_layer_fx_fs`: four targets -- lo, hi, an RGBA16F emissive buffer, an R8 keep mask -- the
  same blending) with `scene::Fx2DFrame::params` at buffer 3 and its mask (R8 unsigned 2D array, LW x 192 x 10) at t16,
  only for a screen whose `Tiles2D::fx[s].on`; blurs the emissive buffer once at a reduced size (the Mac's: a mip level
  and an MPS Gaussian, renderer/metal/compose.mm bloom2D) and binds it and the keep mask at t19 / t20 for quad_fs (q.tiles
  128). Everything else is shared: core/scene/fx2d (the list, the groups, the mask), tiles2d (`lsrc`), the shaders.
