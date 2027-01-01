<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright 2026 the NXAevora contributors -->

# Better Lighting System

## Purpose

The Better Lighting System (BLS) is our own lighting pass of NXAevora Engine in the Vulkan renderer. The setting `better_lighting` turns it on or off. Off keeps the game's lighting and the existing effects as they are. On replaces the game's deferred lit draws with our own programs, and the existing effects do not apply their light a second time. Unit 1 swaps the first lit draw for host debug views. Unit 2 swaps it for the host lit program, which gives the game's picture. Phase 2 adds the second lit program for the base ground, the terrain shine, sky ambient and AO target settings, and the diagnostic logs `SNX_BLS_DIAG2` to `SNX_BLS_DIAG4`. The changes are listed in [runtime-changes.md](../../build/runtime-changes.md).

## Settings

The settings are in `engine/src/nx/runtime/settings.txt`, in the card Lighting of the Visuals page.

| Setting | Values | Default | Effect |
| --- | --- | --- | --- |
| `better_lighting` | `0` Off, `1` On | `0` (Off) | Off substitutes no program. On lets a debug view, or else the host lit program, replace the lit draw. |
| `bls_debug_view` | `0` Off, `1` Material, `2` Normal, `3` Roughness, `4` Metalness, `5` Occlusion, `6` Shadow, `7` Terrain mask, `8` Contact shadows | `0` (Off) | Shows one G-buffer channel, mask or shadow view in place of the lit scene. It has no effect while `better_lighting` is Off. |
| `bls_terrain_shine` | `0.0` to `1.0` | `0.5` | Scales the reflection and the sun highlight on terrain pixels and raises their roughness floor. `1.0` gives the game's own picture. It has no effect while `better_lighting` is Off. |
| `bls_sky_ambient` | `0.0` to `1.0` | `0.5` | Tints the indirect light towards the sky hue on up-facing surfaces and the ground hue on down-facing surfaces. `0.0` gives the game's own picture. It has no effect while `better_lighting` is Off. |
| `bls_ao_target` | `0` Indirect only, `1` As before | `0` (Indirect only) | Chooses whether the host AO darkens only the ambient and reflection terms in the BLS lit pass or the whole lit colour after the lit draws. |
| `bls_contact_shadows` | `0.0` to `1.0` | `1.0` | Scales the strength of the screen-space contact shadows in both host lit programs. `0.0` gives the picture without contact shadows. It has no effect while `better_lighting` is Off. |

The card Lighting comes after the card Colour grading and before the card Ambient occlusion.

## The frame and the substitution

The substitution runs in `vk_render_draw` in `engine/src/nx/gpu/vk/render.c`, after the renderer chooses the fragment program of the draw. The renderer replaces the program only when all these conditions hold, and the interface check below passes.

- The setting `better_lighting` is On.
- The fragment program has the hash `0x89619027ba43e5d3` (`BLS_LIT_HASH`), or it has the hash `0xfddd1ce88da11da0` (`BLS_LIT_HASH_SECOND`) and the debug view is Off or Contact shadows.
- The program has no variant key. A draw with a variant key is drawn by the game's program, and one line says so for the session.

The debug view or a host lit program then replaces the program, as [The lit program](#the-lit-program) describes.

Before the substitution of the first lit program, `bls_iface` in `engine/src/nx/gpu/vk/bls.c` compares the game program with the table in `engine/src/nx/gpu/vk/bls_math.h`. The table has 13 texture slots, with their handles and types, and the constant banks 1, 3, 4 and 16. Each game program object is compared once. A difference turns the substitution off for the rest of the run, and one line names the first difference.

The host program copies the game program's interface: the ShaderInfo, the textures, the constant banks, the render scale and the push constants. The game program stays in `sh.fs0`, so the other hooks still see it.

The host modules are made once and kept for the process, because the pipeline cache key holds the module handle. A debug view module or a first lit module that cannot be made turns the substitution off for the rest of the run, and one line is written. [The lit program](#the-lit-program) describes a failure of the second lit program.

The host program reads each G-buffer texture at the pixel that the game program reads. The rule is `bls_fetch_pixel` in `bls_math.h`. It is the rule that the shader translator gives the game program, in `scaled_coords` in `engine/src/nx/gpu/shader/spirv_translate.c`. The push constants tell, for each slot, whether the pixel is scaled and whether it keeps the fragment's own position. So the views line up with the scene at each render resolution.

## The debug views and the log lines

Each of the views 1 to 7 is one build of `engine/src/nx/gpu/vk/shaders/bls_debug.frag`, with the define `BLS_VIEW` set from 1 to 7. Each of these views writes an opaque colour to every pixel of the scene. View 8 is not a build of that shader. The two host lit programs draw it in place of their lit colour.

- Material: a colour from the palette of the 6-bit material id. The id is in the alpha byte of the base colour texture (slot 4). The palette has 4 levels for each channel. The colour is at full strength when the sun shadow bit is set, and at half strength when it is not.
- Normal: the decoded normal of the normal texture (slot 0), mapped from the range minus 1 to 1 to the range 0 to 1.
- Roughness: the alpha of the normal texture, shown as grey.
- Metalness: the green channel of the metal texture (slot 5), shown as grey.
- Occlusion: one minus the red channel of the metal texture, shown as grey.
- Shadow: the red channel of the sun shadow mask (slot 10) for a pixel whose material has the sun shadow bit. Other pixels are blue.
- Terrain mask: red for a pixel with the material byte 66 and an empty `0x2E` record, which is a terrain pixel for `bls_terrain_shine`. A pixel with the material byte 66 and a filled `0x2E` record is yellow. Each other pixel is the base colour at 25 percent.
- Contact shadows (view 8): red is the shadow that the contact shadows add, and blue is the shadow that the game has already.

The renderer writes a line that starts with `bls: lit` for each lit program hash. It writes the line at the first draw and at each change of a printed value. The line gives the depth and stencil state, the targets, the draw counts and topology, and the address, size and format of the textures with the handles 0x2A, 0x2E, 0x34, 0x36 and 0x3A. The renderer writes at most 16 such lines for each hash in a session. The line is written while `better_lighting` is On, also when the debug view is Off.

Other lines report a refusal. One names the first interface difference. One names a variant key. One names a module that cannot be made, for a debug view or for the lit program.

## The lit program

With `better_lighting` On and the debug view Off or Contact shadows, the lit draw of the program `0x89619027ba43e5d3` is drawn by the host lit program. Its source is `engine/src/nx/gpu/vk/shaders/bls_lit.frag`. The function `bls_select` in `engine/src/nx/gpu/vk/bls_math.h` chooses the program of each lit draw, with these rules.

- The game's program is drawn unless the setting is On, the program is one of the two lit programs, the draw has no variant key, and the interface check of that program passes.
- When those conditions hold and the debug view is one of the views 1 to 7, the debug view replaces `0x89619027ba43e5d3`, and `0xfddd1ce88da11da0` stays the game's program.
- When those conditions hold and the debug view is Off or Contact shadows, the host lit program of that game program is drawn.

The host lit program is our own program for the behavior of the game's lit program. It is not a copy of the game's program. It reads every value from the game's textures, constant banks and push constants at run time, and it has the game's interface.

The program `0xfddd1ce88da11da0` (`BLS_LIT_HASH_SECOND`) lights the base ground (stencil 1) with its own 16-tap cascade shadow and cloud shadow. When `better_lighting` is On and `bls_debug_view` is Off or Contact shadows, it is replaced by the second variant of `bls_lit.frag` (`BLS_LIT_SECOND=1`). Its own interface check, `bls_iface_second` in `engine/src/nx/gpu/vk/bls.c` and `bls_iface_diff_second` in `bls_math.h`, checks 12 texture slots (`BLS_SLOT_COUNT_SECOND`), the constant banks and the size of bank 1. A difference writes one line, and only the second lit draw keeps the game's program. The first lit program is still replaced.

The cascade shadow map uses texture slot 3. When bit 3 of `pc.texel.x` is set, the second lit program multiplies the map width and height by `render_scale.scale[0].x` (the reciprocal resolution scale) and rounds to the nearest integer, as the guest texture size query does. Both paths through the 16-tap filter use these guest dimensions for their UV offsets. At 1x or with the bit clear the dimensions stay unchanged.

With `better_lighting` and `foliage_light` both On, the first variant of `bls_lit.frag` folds the foliage light into the lit pass. It runs after the fog and the light cookie and before the Contact shadows debug override. It reads the sun colour at bank 3 `0x950` and the sun intensity at `0x95C`, the material id from `u_material`, and `render_scale.scale[2]` (`x` on, `y` strength, `z` debug view, `w` 0). The second variant (`BLS_LIT_SECOND`) has no folded foliage light, but it applies foliage debug views 1 (mask) and 2 (back light) and writes black for views 3 and 4, which need slot `0xC`. `bls_math.h` and `foliage_math.h` hold the pure rules that `engine/tests/bls_math.c` and `engine/tests/foliage_math.c` test.

If the first lit module cannot be made, the substitution is off for the rest of the run, so the game's program is drawn. One line says so: `bls: the lit program cannot make its fragment module: the game's lit program is drawn`. If the second lit module cannot be made, only the second lit draw keeps the game's program, and the line is `bls: the second lit program cannot make its fragment module: the game's lit program is drawn`.

`SNX_ARCEUS_BLS_FAST_4K` defaults to 1. Both host lit programs reuse the projected endpoints of
the contact shadow ray and calculations shared by the shadow taps. This preserves the sample count.
Reordering floating point operations can change rounding. Debug shaders keep their existing programs.

Set 0 to disable the optimizations. Value 2 scales only the contact shadow step count to guest
pixels. Value 3 combines both options. Empty and invalid values select 0. This setting leaves the
Better Lighting System itself under the existing lighting setting.

## The lighting settings

The settings below adjust the host lit programs while `better_lighting` is On.

- Terrain shine (`bls_terrain_shine`, default `0.5`): on a terrain pixel (material byte 66 and an empty `0x2E` record), it scales the reflection and the sun highlight and raises the roughness floor to 0.6. At `1.0`, the picture is the game's own.
- Sky ambient (`bls_sky_ambient`, default `0.5`): tints the indirect light by blending between the sky colour on up-facing surfaces and the down side of the diffuse cube on down-facing surfaces, using the world normal. Only the hue changes, because each colour is divided by its Rec. 709 luma so the brightness of the ambient term stays the same. At `0.0`, the picture is the game's own.
- AO target (`bls_ao_target`, default `0`, Indirect only): when set to Indirect only, the host AO runs before the lit pass and darkens only the ambient and reflection terms in `bls_lit.frag`, as [ambient-occlusion.md](ambient-occlusion.md) describes.
- Contact shadows (`bls_contact_shadows`, default `1.0`): `bls_contact` in `engine/src/nx/gpu/vk/shaders/bls_lit.frag` runs a screen-space ray march in both lit programs, and `engine/src/nx/gpu/vk/bls_math.h` holds the same formulas and constants, which `engine/tests/bls_math.c` tests. The ray goes from the surface toward the sun for 0.5 world units, in 4 to 64 steps by the length of the ray on the screen, and 5 bisections find the entry into the occluder. The occluder thickness is 0.1, with full weight up to half of it and then linear to 0. The amount falls with the distance along the ray as `1 - t * t`, and the bias is 0.002 times the depth. The shadow fades from a view depth of 30 to 60, and from a ray depth of 50 the bias is as large as the thickness, so no shadow is left there. It multiplies the sun shadow of the direct light only, so the ambient, the reflection and the local light do not change. It does not run where the game's sun factor is 0.01 or less, and strength 0 gives the picture without contact shadows. Generated grass neither receives nor casts contact shadows. Because the tall grass card writes the constant world-up normal (0, 1, 0) to the G-buffer normal target in every area, `bls_grass_up` skips grass receivers at both contact-shadow call sites in `bls_lit.frag`, and `bls_contact_occluder_grass` skips grass occluders on occluded march steps using the shared `bls_decode_normal` helper. The decoded normal must satisfy `N.y > 0.999`, `abs(N.x) < 0.02` and `abs(N.z) < 0.02`, defined by `BLS_GRASS_NORMAL_Y_MIN` and `BLS_GRASS_NORMAL_XZ_MAX` in `bls_math.h` and `bls_lit.frag`, so ground flatter than about 1 degree also matches. For each lit pixel, the march takes up to 64 depth reads along the ray plus the bisection, and the cost in a frame was not measured.
- Foliage light (`foliage_light`, default `0`, in the Subsurface scattering card): with `better_lighting` On and the first BLS lit program drawn, the foliage light is folded into the lit pass after the fog and before the Contact shadows debug view, and the separate foliage pass is skipped. The separate pass stays the fallback when `better_lighting` is Off, the interface check refuses, one of the BLS debug views 1 to 7 is chosen, a variant key is present, or in Asagiri mode. The second lit variant has no folded foliage code, so pixels it draws do not get the folded light; this does not trigger the separate pass. [foliage-light.md](foliage-light.md) describes the light.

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

While the variable is set, each measured lit draw is drawn twice, copied and compared, and the counters are read back on each frame. The frame rate drops. In the user's runs it was about 13 to 55 fps, against 60 fps without the variable. To compare against the game's own picture, set `bls_terrain_shine` to `1.0`, `bls_sky_ambient` to `0.0`, `bls_ao_target` to `1` (As before), `bls_contact_shadows` to `0.0` and `foliage_light` to `0`, because other values change the lighting on purpose. The diagnostic does not measure the second lit program.

A frame is a fault when any pixel is in bucket 3 (`h3`) or bucket 4 (`h4`) or is NaN. A fault frame logs one line of the form `bls: diff fault frame=... max_abs=... nan=... cls=...` and the state of up to 8 measured draws (`bls: diff fault draw=... blend=... img34=... img36=...`), with `bank3_49c=...` when the bound range of bank 3 holds it. At most 32 fault frames are logged per run, after which `bls: diff fault: line limit reached` is written.

The compare is skipped for a draw in some cases, for example when the draw samples its own colour attachment or when it has a transform feedback capture. The draw is then drawn once, without the compare. A stage that fails writes one line, `bls: diff off: <stage>: <reason>`, and the diagnostic stays off for the rest of the run.

## The SNX_BLS_DIAG2, SNX_BLS_DIAG3 and SNX_BLS_DIAG4 diagnostics

Three environment variables, all off by default and read once per run, log facts used to design phase 2.

- `SNX_BLS_DIAG2`: logs the G-buffer fragment programs and their bank 6 words (up to 256 materials, `BLS_DIAG2_MAX_MAT`), the lit draw's sky words (up to 512 lines, `BLS_DIAG2_MAX_LIT`), and slot 3 addresses (up to 256 lines, `BLS_DIAG2_MAX_S3`).
- `SNX_BLS_DIAG3`: compares the sky words at the sky draw and at the lit draw (up to 512 lines, `BLS_DIAG3_MAX_LINES`).
- `SNX_BLS_DIAG4`: logs the clear of target `0x2E` and the readable size of bank 3.

## Limits and open points

- The commit records one user test, in Jubilife Village at a render resolution of 2. The views at other resolutions are not checked.
- The debug views write the alpha 1.0 into the scene colour. Whether a later pass that reads the scene alpha behaves differently is not checked.
- The existing passes, the AO, the foliage light and the volumetric fog, read the G-buffer and not the lit colour. Whether they give the same result over a debug view as over the game's lit colour is not checked.
- In one long run, one measured frame near the entry of a cave differed in all material classes. A later run that entered a cave did not show it. The diagnostic logs one measured frame in 300, so a fault of a single frame can be missed.
- The host test `bls_math` in `engine/tests/bls_math.c` covers the pure rules. The host test `bls_shadow_scale` checks both cascade tap paths in the second lit shader. It does not render a scene.
- Contact shadows see only what is in the depth image on the screen. A fine comb of thin lines can stay at the edge of a shadow. A large vertical body gets less contact shadow than it should. A larger thickness gives false shadow behind thin parts such as a foot.

## Plan

The plan of the project has four phases.

- Phase 1: a host lighting program that gives the same picture as the game. Done.
- Phase 2: lighting by material id, with less false shine, while Pokemon and people keep the anime look. It adds sky-linked ambient light and ambient occlusion on the ambient term only. The terrain shine, the sky ambient and the AO on the indirect light are in the code. The terrain shine changes only the terrain pixels. Rock, bark and the other materials keep the shine of the game, because the values that the lit program reads do not separate them from Pokemon and people.
- Phase 3: short contact shadows from depth (written), and the foliage light folded into BLS (written).
- Phase 4: later, with their own switches, half-resolution SSGI with one bounce and a link to a filmic tone map. Not written yet.

The cloud shadow distance and the shadow cascade distance are settings of their own, described in [shadow-settings.md](shadow-settings.md).

## Current state

- Units 1 and 2, the terrain shine, sky ambient and AO target settings, the contact shadows and the foliage light folded into BLS are in the code. With one of the debug views 1 to 7 chosen, On draws that view in place of the lit scene. With the debug view Off or Contact shadows, On draws both lit draws with the host lit programs, as [The lit program](#the-lit-program) describes.
- SSGI and the link to a filmic tone map are not written yet.
- Both `better_lighting` and `bls_debug_view` default to Off. `bls_terrain_shine` defaults to `0.5`, `bls_sky_ambient` defaults to `0.5`, and `bls_ao_target` defaults to `0` (Indirect only).
- With `SNX_BLS_DIFF=1`, the lit program matched the game program in the check scenes: Jubilife Village and the Obsidian Fieldlands in the morning, by day, in the evening and at night, indoors, in a cave, and with a Pokemon close to the camera. In the logged frames the largest difference was at most 0.06, and every `cls` number was 0, so no pixel of any class differed by more than 1 in 16. A run without the variable kept 60 fps.
