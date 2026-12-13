<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright 2026 the NXAevora contributors -->

# DLSS

This guide shows how to turn on NVIDIA DLSS in NXAevora for Pokemon Legends: Arceus on Windows. It starts after the engine is built and the game is recompiled.

## What DLSS does here

DLSS is NVIDIA's upscaler. It builds the picture with NVIDIA's library. With the default settings, the game draws the scene at native size, and DLSS works at that size.

DLSS is experimental. The game path has not been played yet.

## What you need

- An NVIDIA GeForce RTX graphics card. DLSS does not run on other cards.
- The module `snx_upscaler_dlss.dll`. You build it yourself, and it is not in the repository.
- The file `nvngx_dlss.dll`. You get it from the NVIDIA DLSS SDK, in the folder `lib/Windows_x86_64/rel`.

## Put the two files beside the program

Copy `snx_upscaler_dlss.dll` and `nvngx_dlss.dll` into the folder that holds the game's program. The build can copy both files for you when you set its option for that folder. Section 8 of the [engine build guide](../build/engine-build.md#8-build-the-dlss-module-optional) gives the steps for the build and the copy.

The folder must be below the root of a drive, such as `X:\folder`, and not the root itself.

The engine makes a folder named `ngx_data` in the game's cache folder. The cache folder also holds `shader_cache`. The DLSS library uses `ngx_data` for its data, so the folder must be writable. The module checks this. If the folder cannot be made or written, DLSS is not available, and the log says why. The [folders section of the reference](../../engine/docs/USAGE.md#folders) says where the cache folder is.

## Turn it on in the engine menu

On the Graphics page of the engine menu, set these rows.

1. Set Anti-aliasing to TAA. The Upscaler row appears only when this row is TAA.
2. Set Upscaler to DLSS.
3. Set DLSS Model Presets to DLSS 4 Preset K, which is the default, DLSS 4.5 Preset M, or DLSS 4.5 Preset L. This row appears only when the Upscaler row is DLSS.

The Upscaling quality row does not scale the scene with DLSS. It scales the scene only for FSR, XeSS and Spatial. The [engine menu design](../dev/engine/engine-menu.md#display-visuals-graphics-and-performance-pages) describes these rows.

A change to any of these rows applies at the next start of the game. Each row shows a restart mark.

Without `snx_upscaler_dlss.dll` beside the program, the DLSS item of the Upscaler row and the DLSS Model Presets row are grey. You cannot pick them, and the row gives the reason.

A variable that is set in the environment wins over its row. The variables are in the [anti-aliasing and upscaling section of the reference](../../engine/docs/USAGE.md#anti-aliasing-and-upscaling-arceus).

## Check the NVIDIA App

The NVIDIA App has a DLSS override. When the override is on, the game loads the driver's DLSS library and not the file beside the program. The App's preset can then win over the preset that you chose in the engine menu. If the preset seems to have no effect, check this setting in the NVIDIA App.

## The optional self-test

The engine has a self-test for the upscalers. It runs on its own scene, and it does not start the game. With preset K, the default, the result is PASS. With preset M, the result is FAIL. The known deviation of the library is the reset with preset M. The [upscaling guide](../dev/engine/ai-upscaling.md) describes how to run the self-test.

## Legal note

NXAevora does not include or distribute the NVIDIA DLSS SDK or any NVIDIA file. You build the module yourself, and you get `nvngx_dlss.dll` from NVIDIA under NVIDIA's own licence. The licence question of the project is open, in issue #120.

## More details

The contract, the log lines and the limits of the DLSS adapter are in the [DLSS section of the upscaling guide](../dev/engine/ai-upscaling.md#dlss).
