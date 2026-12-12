<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright 2026 the NXAevora contributors -->

# Better Lighting System

## Purpose

The Better Lighting System (BLS) is our own lighting pass of NXAevora Engine in the Vulkan renderer. The setting `better_lighting` turns it on or off. Off keeps the game's lighting and the existing effects as they are. On replaces the game's deferred lit draw with our own lighting, and the existing effects do not apply their light a second time. The lighting is not written yet. Unit 1, the first unit, only swaps the lit draw for host debug views, as the current state below describes. The changes are listed in [runtime-changes.md](../../build/runtime-changes.md).

## Settings

The settings are in `engine/src/nx/runtime/settings.txt`, in the card Lighting of the Visuals page.

| Setting | Values | Default | Effect |
| --- | --- | --- | --- |
| `better_lighting` | `0` Off, `1` On | `0` (Off) | Off substitutes no program. On allows a debug view to replace the lit draw. |
| `bls_debug_view` | `0` Off, `1` Material, `2` Normal, `3` Roughness, `4` Metalness, `5` Occlusion, `6` Shadow | `0` (Off) | Shows one G-buffer channel in place of the lit scene. It has no effect while `better_lighting` is Off. |

The card Lighting comes after the card Colour grading and before the card Ambient occlusion.

## The frame and the substitution

The substitution runs in `vk_render_draw` in `engine/src/nx/gpu/vk/render.c`, after the renderer chooses the fragment program of the draw. The renderer replaces the program only when all these conditions hold, and the interface check below passes.

- The setting `better_lighting` is On, and the debug view is not Off.
- The fragment program has the hash `0x89619027ba43e5d3` (`BLS_LIT_HASH`).
- The program has no variant key. A draw with a variant key is drawn by the game's program, and one line says so for the session.

The program `0xfddd1ce88da11da0` (`BLS_LIT_HASH_SECOND`) is never replaced. The diagnostic line prints it.

Before the substitution, `bls_iface` in `engine/src/nx/gpu/vk/bls.c` compares the game program with the table in `engine/src/nx/gpu/vk/bls_math.h`. The table has 13 texture slots, with their handles and types, and the constant banks 1, 3, 4 and 16. Each game program object is compared once. A difference turns the substitution off for the rest of the run, and one line names the first difference.

The host program copies the game program's interface: the ShaderInfo, the textures, the constant banks, the render scale and the push constants. The game program stays in `sh.fs0`, so the other hooks still see it.

The host modules are made once and kept for the process, because the pipeline cache key holds the module handle. A module that cannot be made turns the substitution off for the rest of the run, and one line is written.

The host program reads each G-buffer texture at the pixel that the game program reads. The rule is `bls_fetch_pixel` in `bls_math.h`. It is the rule that the shader translator gives the game program, in `scaled_coords` in `engine/src/nx/gpu/shader/spirv_translate.c`. The push constants tell, for each slot, whether the pixel is scaled and whether it keeps the fragment's own position. So the views line up with the scene at each render resolution.

## The debug views and the log lines

Each view is one build of `engine/src/nx/gpu/vk/shaders/bls_debug.frag`, with the define `BLS_VIEW` set from 1 to 6. Each view writes an opaque colour to every pixel of the scene.

- Material: a colour from the palette of the 6-bit material id. The id is in the alpha byte of the base colour texture (slot 4). The palette has 4 levels for each channel. The colour is at full strength when the sun shadow bit is set, and at half strength when it is not.
- Normal: the decoded normal of the normal texture (slot 0), mapped from the range minus 1 to 1 to the range 0 to 1.
- Roughness: the alpha of the normal texture, shown as grey.
- Metalness: the green channel of the metal texture (slot 5), shown as grey.
- Occlusion: one minus the red channel of the metal texture, shown as grey.
- Shadow: the red channel of the sun shadow mask (slot 10) for a pixel whose material has the sun shadow bit. Other pixels are blue.

The renderer writes a line that starts with `bls: lit` for each lit program hash. It writes the line at the first draw and at each change of a printed value. The line gives the depth and stencil state, the targets, the draw counts and topology, and the address, size and format of the textures with the handles 0x2A, 0x2E, 0x34, 0x36 and 0x3A. The renderer writes at most 16 such lines for each hash in a session. The line is written while `better_lighting` is On, also when the debug view is Off.

Three other lines report a refusal. One names the first interface difference. One names a variant key. One names a module that cannot be made.

## Limits and open points

- The commit records one user test, in Jubilife Village at a render resolution of 2. The views at other resolutions are not checked.
- The debug views write the alpha 1.0 into the scene colour. Whether a later pass that reads the scene alpha behaves differently is not checked.
- The existing passes, the AO, the foliage light and the volumetric fog, read the G-buffer and not the lit colour. Whether they give the same result over a debug view as over the game's lit colour is not checked.
- The host test `bls_math` in `engine/tests/bls_math.c` covers the pure rules. The shader and the GPU path have no host test.

## Plan

The plan of the project has four phases.

- Phase 1: a host lighting program that gives the same picture as the game.
- Phase 2: lighting by material id, which gives less false shine on terrain, rock and bark, while Pokemon and people keep the anime look. It adds sky-linked ambient light and ambient occlusion on the ambient term only.
- Phase 3: short contact shadows from depth, and the foliage light folded into BLS.
- Phase 4: later, with their own switches, half-resolution SSGI with one bounce and a link to a filmic tone map.

The cloud shadow distance and the shadow cascade distance are out of scope.

## Current state

- Unit 1 only. With the debug view chosen, On draws that view in place of the lit scene. With the debug view Off, On draws the game's lit draw unchanged.
- The lighting itself is not written yet.
- Only the program `0x89619027ba43e5d3` is replaced. The program `0xfddd1ce88da11da0` stays the game's.
- Both settings default to Off.
