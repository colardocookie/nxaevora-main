<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright 2026 the NXAevora contributors -->

# Build NXAevora Engine on macOS

Use an Apple silicon Mac with macOS 13 or later. The `macos` preset builds
the command-line engine for arm64 with Xcode’s Clang. It targets macOS 13.0.
Intel Macs and a Finder app bundle are outside this build.

## Install the tools

Install Xcode or run `xcode-select --install` for the Command Line Tools.
Install [Homebrew](https://brew.sh/) and use a checkout path without spaces
because FFmpeg’s configure step requires one. Use CMake 3.25 or newer.

```sh
brew install cmake git llvm ninja pkgconf glslang spirv-tools molten-vk vulkan-loader vulkan-headers patchutils nasm
```

For KosmicKrisp on macOS 26 or later, also run `brew install mesa`.

## Configure and build

From the repository root, enter `engine` and stay there for the remaining
commands. Homebrew’s LLVM provides the recompiler libraries. The preset uses
Ninja and builds SDL3 from the pinned sources with the options below.
Disabling deployment keeps the build from replacing existing runtime copies.

```sh
cd engine
cmake --preset macos \
  -DSNX_LLVM_CONFIG="$(brew --prefix llvm)/bin/llvm-config" \
  -DCMAKE_DISABLE_FIND_PACKAGE_SDL3=ON \
  -DSNX_DEPLOY=OFF
cmake --build --preset macos --parallel "$(sysctl -n hw.ncpu)"
build/macos/nxaevora-engine --help
```

The first configure downloads dependencies into `.cache/cpm` and builds
FFmpeg and OpenSSL. To start over with the downloads intact, use a fresh
build directory. If you change the LLVM installation, configure again with
the new `llvm-config` path.

The recompiler reserves a 64 MiB stack for each secondary LLVM worker.
The JIT loads ELF objects with the Darwin calling convention into
`MAP_JIT` memory. The ahead-of-time linker produces an arm64 Mach-O dynamic
library with an ad hoc signature and the filename `<Game>_code.so`.

## Choose a Vulkan driver

The engine requires Vulkan 1.3. Use one driver configuration per process.
On macOS 26 or later, try KosmicKrisp first. The earlier M4 port tests found
a higher sampler limit with KosmicKrisp than with MoltenVK. Driver versions
and supported features can vary.

**KosmicKrisp** runs through the Vulkan loader. Check that the Mesa
installation includes the manifest before using it.

```sh
unset SDL_VULKAN_LIBRARY VK_ICD_FILENAMES
export VK_DRIVER_FILES="$(brew --prefix mesa)/share/vulkan/icd.d/kosmickrisp_mesa_icd.aarch64.json"
test -f "$VK_DRIVER_FILES"
```

**MoltenVK** can load directly from beside the executable. To switch back
from KosmicKrisp, clear the overrides in the same shell.

```sh
unset SDL_VULKAN_LIBRARY VK_DRIVER_FILES VK_ICD_FILENAMES
cp "$(brew --prefix molten-vk)/lib/libMoltenVK.dylib" build/macos/
```

Windowed and headless runs look for a Vulkan library in this order.

1. Use the explicit library path in `SDL_VULKAN_LIBRARY` when set.
2. If `VK_DRIVER_FILES` or `VK_ICD_FILENAMES` names a driver, look for
   `libvulkan.1.dylib` in `/opt/homebrew/lib`, then `/usr/local/lib`.
   If neither loader exists, the runtime warns and continues the search.
3. Look for `libMoltenVK.dylib` beside the executable, then in
   `../Frameworks` relative to its directory.
4. Try the two loader paths in the same order.

A runtime copy outside the build folder can use the MoltenVK library
deployed beside it. The engine tries a hard link first and copies the file
if linking fails. A requested ICD takes precedence when a loader is available.

## Run the host tests

```sh
ctest --test-dir build/macos --output-on-failure --parallel "$(sysctl -n hw.ncpu)"
```

The macOS tests cover driver discovery and deployment, data directories,
host page sizes and Mach-O linking. The Mach-O test requires a compiler
that can produce arm64 macOS objects. The `aot_variants` test is disabled
on macOS because its fixture combines an ELF cache unit with a Mach-O module.
Some memory tests require 4 KiB host pages and skip on 16 KiB systems.

For optional offscreen Vulkan tests, add `-DSNX_TEST_VULKAN=ON` to the
configure command and rebuild. Select a driver in the same shell before
running CTest. If using bundled MoltenVK, place the library beside each
Vulkan test executable too.

## Data and runtime behavior

By default the engine uses `~/Library/Application Support/nxaevora`.
A portable `.nxaevora` folder beside the executable takes precedence.
Use `--data DIR` to select another location. The engine also recognizes
the older `~/Library/Application Support/scarletnx` folder.

| Subdirectory | Contents |
| --- | --- |
| `recompiled/` | Runtime copies and game modules, grouped by title ID |
| `config/` | `app.ini` and per-game settings |
| `state/` | Logs and `threads.txt` |
| `cache/` | Cached data and compiled units |

The unit cache tries to keep a tenth of its disk free. When it cannot
make enough room by removing older units, new units must be compiled
again on subsequent runs.

To recompile your own decrypted game folder or NRO, supply its path.
The engine includes no game files.

```sh
build/macos/nxaevora-engine recompile /path/to/decrypted-game
```

Use the resulting program path with `build/macos/nxaevora-engine run PROGRAM`.
The SDL window requests Retina resolution and raises itself at startup.
If input appears unresponsive, check the log for window focus changes and
the first keyboard, gamepad or joystick button event.

macOS uses memory comparisons for changes that Linux can detect with
written-page tracking. Guest memory aliases use copies. Driver features
such as geometry shaders, transform feedback and conditional rendering
can affect rendering and performance. Host tests alone cannot establish
game compatibility.
