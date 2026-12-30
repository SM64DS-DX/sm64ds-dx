# Third-party notices

SM64DS DX is built from these parts. Each keeps its own licence; the full texts are in the `Licences` folder next to
this file (and inside the app, under `Contents/Resources/Licences`).

| Part | Where it is used | Licence | Text |
|---|---|---|---|
| SM64DS DX, and the Super Mario 64 DS decompilation it is built on (the game's C and C++ code) | the whole app | MIT | `LICENSE-SM64DS-DX.txt` |
| WABT's wasm2c runtime (`wasm-rt-impl.c`, `wasm-rt-mem-impl.c`, `wasm-rt-exceptions-impl.c`) | compiled into the app | Apache License 2.0 | `LICENSE-wabt.txt` |
| wasi-libc (the C library the game code is built against) | compiled into the game code | MIT, Apache License 2.0, Apache 2.0 with LLVM exception (choose one) | `LICENSE-wasi-libc*.txt` |
| LLVM libc++ and compiler-rt (WASI runtimes) | compiled into the game code | Apache License 2.0 with LLVM exception | `LICENSE-llvm-runtimes.txt` |
| Rain and thunder sounds | `Contents/Resources/sounds` | Pixabay Content License | `sounds/CREDITS.md` inside the app |

No part of Nintendo's game is included. The game's data is read from your own copy of the cartridge when the app
starts.

The optional HD Texture Pack and HD Voice Pack are separate downloads with their own credits (`CREDITS.md` in each
pack).
