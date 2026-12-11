<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright 2026 the NXAevora contributors -->

# Building NXAevora Engine on macOS (Apple silicon)

This guide explains how to build `engine/`, NXAevora Engine, natively on a Mac with Apple silicon (M series, arm64).
The commands are the ones of the CI job `macOS arm64 build and test` in
[macos.yml](../../.github/workflows/macos.yml). Intel Macs are not supported.

## State

Read this first.

- The build and its tests pass on Apple silicon. The CI job builds the engine on GitHub's `macos-15` runner (a
  virtual M1, macOS 15.8, Xcode 16.4, so its GPU results are not those of a real Mac) and runs the ctest suite there.
  On 2026-12-11, 329 of 329 tests passed. Nine of them were skips, among them `memory_alias`, `memory_alias_copies`
  and `memory_own`, which skip on a host without 4 KiB pages. So the suite does not test guest memory on a Mac's own
  16 KiB pages. The end-to-end smoke (a recompiled program run with Vulkan) runs only in a build with
  `-DSNX_TEST_VULKAN=ON`. One test, `aot_variants`, is turned off on macOS because it links an ELF unit into a Mach-O
  module.
- On a real Mac (an M4 with macOS 27.2.1) the same build passes too, except `unit_cache`, which fails on a disk with
  less than a tenth free (see [the unit cache's disk rule](#the-unit-caches-disk-rule)). The five Vulkan tests pass
  4 of 5 on MoltenVK and 5 of 5 on KosmicKrisp (see [step 6](#6-choose-the-vulkan-driver)).
- No game has run on a Mac with this code yet. The CI never runs a game, because it has no game files. Nobody on the
  project has run a game on a Mac yet.
- The engine this code comes from (ScarletNX) had a macOS port, which this project removed on 2026-11-20 and restored
  now. In that port, a game's code loaded and ran on a Mac, but the frame stopped at the title background, without
  the logo or the menu. The cause was not found. The original project also reports a GPU lockup on MoltenVK in one
  game's opening cutscene ("firmware-detected lockup", the device is lost). It is not fixed there either. Expect the
  same here until a run on a Mac shows otherwise.

## Requirements

- A Mac with Apple silicon and macOS 13 or later. The build sets the deployment target to 13.0.
- Xcode, or the Xcode Command Line Tools (`xcode-select --install`). The build uses Xcode's Clang (AppleClang).
- [Homebrew](https://brew.sh/), in its Apple silicon prefix `/opt/homebrew`.
- CMake 3.25 or later. The CI runner has CMake preinstalled. On your Mac, install it with Homebrew (see step 1).
- Free disk space. The build folder took about 1 GB on an M4. The game's dump, its recompiled folder and the caches
  come on top, and the unit cache wants a tenth of the disk free (see
  [the unit cache's disk rule](#the-unit-caches-disk-rule)).
- A path without spaces for the clone. The FFmpeg build fails when a path has a space.

## 1. Install the packages

Install the formulas of the CI job, and also `cmake` and `git`. On macOS 26 or later also install `mesa`, which has
KosmicKrisp, the Vulkan driver this guide recommends there (step 6):

```sh
brew update
brew install cmake git llvm ninja pkgconf glslang spirv-tools molten-vk vulkan-loader vulkan-headers patchutils nasm
brew install mesa   # macOS 26 or later
```

- `llvm` is Homebrew's LLVM. The recompiler links its libraries, and the build finds it through `llvm-config` (step 3).
  The compiler stays Xcode's Clang.
- `molten-vk` is MoltenVK, a Vulkan driver that runs on Metal. Homebrew's MoltenVK 1.4.2 reports Vulkan 1.3.357 on
  an M4, which meets the engine's need for a Vulkan 1.3 device.
- `mesa` is Mesa, whose KosmicKrisp is another Vulkan driver on Metal. Homebrew's mesa 26.3.2 reports Vulkan 1.4.363 on
  an M4. It needs macOS 26 or later and Apple silicon.
- `vulkan-loader` and `vulkan-headers` are the Vulkan loader and headers. KosmicKrisp runs through the loader.

## 2. Get the source

Clone this repository and check out the branch `macos/port`, which holds the macOS port. Then go to its `engine`
folder:

```sh
git checkout macos/port
cd engine
```

Run all of the next commands in the `engine` folder.

## 3. Configure

```sh
cmake --preset macos -DSNX_LLVM_CONFIG="$(brew --prefix llvm)/bin/llvm-config" -DCMAKE_DISABLE_FIND_PACKAGE_SDL3=ON
```

- The `macos` preset builds for arm64 with `clang` and `clang++` (Xcode's), with the deployment target 13.0, the
  Ninja generator, and the build folder `engine/build/macos`.
- `SNX_LLVM_CONFIG` names Homebrew's LLVM.
- `CMAKE_DISABLE_FIND_PACKAGE_SDL3=ON` makes the build fetch and build its own SDL3, as the CI does, and not use one
  that Homebrew may have installed.
- The first configure downloads the third-party sources into `engine/.cache/cpm`, and builds FFmpeg and OpenSSL. That
  takes a while.
- The CI also passes `-DSNX_TEST_VULKAN=ON`, which adds the Vulkan tests, and `-DSNX_DEPLOY=OFF`. You do not need them
  to build.

## 4. Build

```sh
cmake --build --preset macos --parallel "$(sysctl -n hw.ncpu)"
```

The program is `engine/build/macos/nxaevora-engine`, an arm64 Mach-O executable. The linker signs it ad hoc, because
Apple silicon runs no unsigned code.

Check that it starts:

```sh
build/macos/nxaevora-engine --help
```

## 5. Run the tests (optional)

```sh
ctest --test-dir build/macos --output-on-failure --no-tests=error --timeout 900 --parallel 3
```

The Vulkan tests (with `-DSNX_TEST_VULKAN=ON`) need a Vulkan driver. The CI copies
`$(brew --prefix molten-vk)/lib/libMoltenVK.dylib` next to `nxaevora-engine`, `snx-test-vulkan` and
`snx-test-astc-vulkan` before it runs them. To run them on KosmicKrisp, set `VK_DRIVER_FILES` as in step 6.

## 6. Choose the Vulkan driver

A Mac has two Vulkan drivers that run on Metal. Both were measured on an M4 with macOS 27.2.1, with the same five
Vulkan tests:

| Driver | Device line | Samplers per shader stage (ordinary sets) | The five Vulkan tests |
| --- | --- | --- | --- |
| MoltenVK 1.4.2 (Homebrew `molten-vk`) | Apple M4, Vulkan 1.3.357 | 16 | 4 of 5: an atomic operation on a 3D storage image is not applied |
| KosmicKrisp (Homebrew `mesa` 26.3.2) | Apple M4, Vulkan 1.4.363 | 1048576 | 5 of 5 |

**On macOS 26 or later, use KosmicKrisp.** It passes every Vulkan test, and its limits hold the engine's descriptor
layout as it is. MoltenVK has 16 samplers per shader stage in ordinary descriptor sets, fewer than the engine's layout
wants (the engine says so in a log line), and it does not apply atomic operations on 3D storage images. None of the 258
programs in the project's shader corpus uses such an atomic, so the second limit is not known to matter for a game.
The original project also reports a GPU lockup on MoltenVK that it did not see on KosmicKrisp. On a Mac older than
macOS 26, MoltenVK is the only choice.

KosmicKrisp is still experimental. The original project reports that on it transform feedback is not captured, a
custom border colour becomes black or white, and wireframe draws are solid. Which driver is faster depends on the
scene.

**KosmicKrisp.** Name its driver file in `VK_DRIVER_FILES`:

```sh
export VK_DRIVER_FILES=/opt/homebrew/share/vulkan/icd.d/kosmickrisp_mesa_icd.aarch64.json
build/macos/nxaevora-engine ...
```

**MoltenVK.** Leave `VK_DRIVER_FILES` unset, and put MoltenVK beside the program, so that the engine uses one known
copy:

```sh
cp "$(brew --prefix molten-vk)/lib/libMoltenVK.dylib" build/macos/
```

Use only one MoltenVK in a process. The original project saw a crash when SDL loaded one copy of MoltenVK and the
Vulkan loader took another copy from Homebrew's driver folder.

**How the engine picks the Vulkan library.** With a window and without one, in this order:

1. The library that `SDL_VULKAN_LIBRARY` names.
2. When `VK_DRIVER_FILES` or `VK_ICD_FILENAMES` names a driver: the Vulkan loader, `/opt/homebrew/lib/libvulkan.1.dylib`
   or `/usr/local/lib/libvulkan.1.dylib`, which then runs the driver they name. If neither loader is there, the log says
   so in one warning, and the next step applies.
3. `libMoltenVK.dylib` beside the program, or in `../Frameworks` from the program's folder (`snx_vulkan_driver` in
   `src/common/utilities/common.c`).
4. The Vulkan loader in `/opt/homebrew/lib` or `/usr/local/lib`, with the drivers it finds itself.

The log line `vulkan: the Vulkan library at <path>` names the library the engine applied. The device line after it
names the device and its Vulkan version, which tells the two drivers apart (1.3.357 for MoltenVK, 1.4.363 for
KosmicKrisp in the table above).

**A game's copy of the runtime.** When the engine recompiles a game, it copies itself into the game's folder (see
step 8). On macOS it also puts the MoltenVK it carries next to that copy (`snx_deploy_vulkan_driver`). It makes a
link to its own copy where the disk allows one, else a copy. If the engine itself has no `libMoltenVK.dylib` beside
it, the game's folder gets none. A copy that fails is written to the output, and it does not stop the run. A game
folder that lost its driver gets it again from the engine. `VK_DRIVER_FILES` still picks KosmicKrisp for a game whose
folder holds MoltenVK, because the environment comes first.

## 7. The data folder

On macOS the user's data folder is `~/Library/Application Support/nxaevora`. The engine keeps its other files in
folders under it:

| Folder | What it holds |
| --- | --- |
| `~/Library/Application Support/nxaevora` | The data folder: `recompiled/` (the recompiled games, one folder for each title ID) and `work/` |
| `~/Library/Application Support/nxaevora/config` | The settings: `app.ini` and the games' `.ini` files |
| `~/Library/Application Support/nxaevora/state` | The logs and `threads.txt` |
| `~/Library/Application Support/nxaevora/cache` | The caches |

The macOS build does not use the XDG folders (`~/.config`, `~/.local/state`, `~/.cache`). The `[folders]` section of
`app.ini` can move the state and cache folders. A `.nxaevora` folder beside the program takes the place of the user's
data folder (a portable install). `--data DIR` names another data folder. The engine also recognizes an older
version's folder, `~/Library/Application Support/scarletnx`.

### The unit cache's disk rule

The unit cache keeps the game's compiled code units on disk, so that the next run does not compile them again. It
always leaves a tenth of its disk free (`room` in `src/nx/loader/unit_cache.c`). When a unit would cut into that tenth,
the cache first removes its oldest units. If that does not make room, the unit is not cached, and the log says once
`unit cache: ... GB free on ..., under the ... GB (a tenth of ... GB) it leaves free: units without room are not
cached`. The game still runs, but those units are compiled again in each run. The test `unit_cache` fails on such a
disk for the same reason. Keep more than a tenth of the disk free, for example more than 50 GB on a 500 GB disk.

## 8. Recompile and start a game

You need your own dump of the game, decrypted (a folder), or an NRO. The engine does not include any game files.

Recompile the game. This makes the game's folder in the data folder, and does not start it:

```sh
build/macos/nxaevora-engine recompile /path/to/decrypted-game
```

Start the game. Name its program, or its folder with `--game`:

```sh
build/macos/nxaevora-engine run PROGRAM
build/macos/nxaevora-engine --game="$HOME/Library/Application Support/nxaevora/recompiled/<title ID>"
```

`nxaevora-engine --help` lists every command and option. `nxaevora-engine -r -h` (or `--recompile --help`) lists the
options of the recompile. The game's module on macOS is `<Game>_code.so`. It is an arm64 Mach-O dynamic library, made
by the engine's own Mach-O linker, although its name ends in `.so`. The first run in a terminal asks the setup
questions (language, folders, first user). `--no-setup` skips them.

## What is missing

- **No app bundle and no menu.** This build is a command-line program only. There is no `.app`, no Finder start and no
  launcher window. The old ScarletNX app (its Swift frontend and its menu) depended on the start GUI, which this project
  removed on 2026-12-08.
- **No written-page tracking.** To find the guest memory the game wrote, the engine uses the write watch on Windows
  and `userfaultfd` with `PAGEMAP_SCAN` on Linux (`plat_ww_scan`). macOS has neither, so the scan says it cannot tell,
  and the engine compares the memory's contents instead. That is correct, but slower.
- **No shared memory views.** On Linux, two guest addresses of the same memory are the same host pages (a memfd). On
  macOS the engine copies between them instead, as it does on Windows.
- **No upscalers.** The DLSS, FSR and XeSS adapters are Windows-only.
- **MoltenVK lacks some Vulkan features** that the renderer uses when a driver has them: geometry shaders, transform
  feedback, conditional rendering and video decode. The engine runs without them, but scenes that use them can draw
  wrong or run slowly. The original project measured one cutscene at about 2 frames a second on MoltenVK, because
  MoltenVK has no conditional rendering. Use KosmicKrisp where the Mac can (step 6).
- **No video decode on the GPU with MoltenVK.** It has no H.264 decode queue (measured on the M4), so FFmpeg decodes
  the game's movies on the CPU. KosmicKrisp's decode queue was not checked.
- **No automatic driver choice.** The engine does not pick KosmicKrisp by itself. Name it with `VK_DRIVER_FILES`
  (step 6).
- **Not tested with a game.** See [State](#state).

## Clean build

Delete the build folder `engine/build/macos`, and run steps 3 and 4 again. The downloads in `engine/.cache/cpm` are kept.
