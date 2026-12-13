<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright 2026 the NXAevora contributors -->

# Better Lighting System

## Purpose

The Better Lighting System (BLS) is our own lighting pass of NXAevora Engine in the Vulkan renderer. The setting `better_lighting` turns it on or off. Off keeps the game's lighting and the existing effects as they are. On replaces the game's deferred lit draw with our own program, and the existing effects do not apply their light a second time. The lighting itself is not written yet. Unit 1 swaps the lit draw for host debug views. Unit 2 swaps it for the host lit program, which gives the game's picture. The sections below describe both units. The changes are listed in [runtime-changes.md](../../build/runtime-changes.md).

## Settings

The settings are in `engine/src/nx/runtime/settings.txt`, in the card Lighting of the Visuals page.

| Setting | Values | Default | Effect |
| --- | --- | --- | --- |
| `better_lighting` | `0` Off, `1` On | `0` (Off) | Off substitutes no program. On lets a debug view, or else the host lit program, replace the lit draw. |
| `bls_debug_view` | `0` Off, `1` Material, `2` Normal, `3` Roughness, `4` Metalness, `5` Occlusion, `6` Shadow | `0` (Off) | Shows one G-buffer channel in place of the lit scene. It has no effect while `better_lighting` is Off. |

The card Lighting comes after the card Colour grading and before the card Ambient occlusion.

## The frame and the substitution

The substitution runs in `vk_render_draw` in `engine/src/nx/gpu/vk/render.c`, after the renderer chooses the fragment program of the draw. The renderer replaces the program only when all these conditions hold, and the interface check below passes.

- The setting `better_lighting` is On.
- The fragment program has the hash `0x89619027ba43e5d3` (`BLS_LIT_HASH`).
- The program has no variant key. A draw with a variant key is drawn by the game's program, and one line says so for the session.

The debug view or the host lit program then replaces the program, as [The lit program](#the-lit-program) describes.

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

Other lines report a refusal. One names the first interface difference. One names a variant key. One names a module that cannot be made, for a debug view or for the lit program.

## The lit program

With `better_lighting` On and the debug view Off, the lit draw of the program `0x89619027ba43e5d3` is drawn by the host lit program. Its source is `engine/src/nx/gpu/vk/shaders/bls_lit.frag`. The function `bls_select` in `engine/src/nx/gpu/vk/bls_math.h` chooses the program of each lit draw, with these rules.

- The game's program is drawn unless the setting is On, the program is `0x89619027ba43e5d3`, the draw has no variant key, and the interface check passes.
- When those conditions hold and the debug view is not Off, the debug view is drawn.
- When those conditions hold and the debug view is Off, the host lit program is drawn.

The host lit program is our own program for the behavior of the game's lit program. It is not a copy of the game's program. It reads every value from the game's textures, constant banks and push constants at run time, and it has the game's interface.

The program `0xfddd1ce88da11da0` (`BLS_LIT_HASH_SECOND`) is never replaced. It stays the game's program, and the `bls: lit` lines print it.

If the lit module cannot be made, the substitution is off for the rest of the run, so the game's program is drawn. One line says so: `bls: the lit program cannot make its fragment module: the game's lit program is drawn`.

## The SNX_BLS_DIFF diagnostic

`SNX_BLS_DIFF` is an environment variable, read one time in a run. It is not a setting in `settings.txt`. It compares the game's lit draw with the host program. It is a diagnostic only.

The variable takes these values.

- `0`, an empty text or no value: off. The renderer runs no new code.
- `1`: compare. At each lit draw that a host program replaces, the game's program draws first. Colour target 0 is copied, and then the selected host program draws. A compute pass compares the two results. With a debug view chosen, the debug view is the program that is compared.
- `self`: the game's program draws twice at each lit draw that the lit program would take, whatever the debug view is. The compare must show no difference.
- Any other text: invalid. One line says so, and the diagnostic stays off for the run.

Both `1` and `self` need `better_lighting` On.

A measured frame writes one line of this form, when the schedule below asks for it: `bls: diff frame=... mode=... draws=... px=... h0=... h4=... nan=... max_abs=... cls=...`. The fields have these meanings.

- `frame`: the number of the measured frame, counted from 1 in the run. The count does not follow the game's frame numbers.
- `mode`: `1` or `self`.
- `draws`: the number of measured draws in the frame.
- `px`: the number of pixels compared. It is the sum of `h0` to `h4`.
- `h0` to `h4`: the number of pixels in each bucket of the largest relative difference of the three colour channels. `h0` holds the pixels with no difference. `h1` holds the pixels up to 1 in 64, `h2` the pixels up to 1 in 16, `h3` the pixels up to 1 in 4, and `h4` the pixels above 1 in 4. The relative difference is the difference divided by the larger of the two values, and the denominator is at least 0.0001.
- `nan`: the number of pixels in which a channel has two values that are not finite.
- `max_abs`: the largest absolute difference of the finite values in the frame.
- `cls`: eight numbers, one for each material class. The class is the shading model of bits 6 and 7 of the material id, times two, plus the roughness remap bit 5. Each number counts the pixels above 1 in 16 in its class. The class comes from the alpha byte of the base colour texture (slot 4). The numbers stay zero when that texture cannot be used as the source, for example when it is not the size of colour target 0.

A line is written for the measured frames 1 to 8, and then for each 300th measured frame after them, which is frame 308, frame 608 and so on. At most 64 lines are written for a run.

While the variable is set, each measured lit draw is drawn twice, copied and compared, and the counters are read back on each frame. The frame rate drops. In the user's runs it was about 13 to 55 fps, against 60 fps without the variable.

The compare is skipped for a draw in some cases, for example when the draw samples its own colour attachment or when it has a transform feedback capture. The draw is then drawn once, without the compare. A stage that fails writes one line, `bls: diff off: <stage>: <reason>`, and the diagnostic stays off for the rest of the run.

## Limits and open points

- The commit records one user test, in Jubilife Village at a render resolution of 2. The views at other resolutions are not checked.
- The debug views write the alpha 1.0 into the scene colour. Whether a later pass that reads the scene alpha behaves differently is not checked.
- The existing passes, the AO, the foliage light and the volumetric fog, read the G-buffer and not the lit colour. Whether they give the same result over a debug view as over the game's lit colour is not checked.
- In one long run, one measured frame near the entry of a cave differed in all material classes. A later run that entered a cave did not show it. The diagnostic logs one measured frame in 300, so a fault of a single frame can be missed.
- The host test `bls_math` in `engine/tests/bls_math.c` covers the pure rules. The shader and the GPU path have no host test.

## Plan

The plan of the project has four phases.

- Phase 1: a host lighting program that gives the same picture as the game.
- Phase 2: lighting by material id, which gives less false shine on terrain, rock and bark, while Pokemon and people keep the anime look. It adds sky-linked ambient light and ambient occlusion on the ambient term only.
- Phase 3: short contact shadows from depth, and the foliage light folded into BLS.
- Phase 4: later, with their own switches, half-resolution SSGI with one bounce and a link to a filmic tone map.

The cloud shadow distance and the shadow cascade distance are out of scope.

## Current state

- Units 1 and 2 are in the code. With a debug view chosen, On draws that view in place of the lit scene. With the debug view Off, On draws the lit draw with the host lit program, as [The lit program](#the-lit-program) describes.
- The lighting itself is not written yet.
- Both settings default to Off.
- With `SNX_BLS_DIFF=1`, the lit program matched the game program in the check scenes: Jubilife Village and the Obsidian Fieldlands in the morning, by day, in the evening and at night, indoors, in a cave, and with a Pokemon close to the camera. In the logged frames the largest difference was at most 0.06, and every `cls` number was 0, so no pixel of any class differed by more than 1 in 16. A run without the variable kept 60 fps.
