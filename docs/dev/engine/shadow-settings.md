<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright 2026 the NXAevora contributors -->

# Shadow settings

## Purpose

The Shadows group in the Visuals page adjusts the game's cloud shadow fade distance, sun shadow draw distance, sharp shadow range and shadow map resolution. The changes are listed in [runtime-changes.md](../../build/runtime-changes.md).

## Settings

The settings are in `engine/src/nx/runtime/settings.txt`, in the group Shadows of the Visuals page.

| Setting | Values | Default | Applies |
| --- | --- | --- | --- |
| `cloud_shadow_distance` | `0.5` to `8.0` | `1.0` | Live |
| `shadow_draw_distance` | `0.5` to `4.0` | `1.0` | Live |
| `sharp_shadow_range` | `0.25` to `2.0` | `1.0` | Live |
| `shadow_map_resolution` | `0` (`1.0x`), `1` (`2.0x`), `2` (`4.0x`) | `0` (`1.0x`) | Next start |

## The cloud shadow distance

The setting `cloud_shadow_distance` multiplies the camera distance over which the cloud shadows fade in. At `1.0`, the game uses its own value.

A host wrapper in `engine/src/nx/runtime/arceus_clock.c` wraps the game's cloud shadow writer at `main+29BFDAC` and scales the ramp start and end after each call. Because the writer copies the scene values again on every call, the scale does not add up. The wrapper chains the cloud phase experiment wrapper when it is installed, and it is installed in every configuration.

The install is refused with a log line if the main module is missing, if `main+29BFDAC` has no dispatch slot, or if compiling the wrapper fails.

## The cascade distance and the sharp range

The setting `shadow_draw_distance` multiplies how far the sun shadows reach. The setting `sharp_shadow_range` multiplies the distance that the near cascade covers. The near cascade splits scale by `sharp_shadow_range` divided by `shadow_draw_distance`, so a larger draw distance alone makes only the far cascade coarser while the near shadows keep their size. A scaled split is held to at most 0.95 of the shadow distance (`ARCEUS_SHADOW_SPLIT_MAX`). At `1.0`, both settings keep the game's own values.

Host wrappers in `engine/src/nx/runtime/arceus_clock.c` and `engine/src/nx/runtime/arceus_shadow.h` wrap the cascade writer at `main+29C42FC`, the reach getter at `main+2A22400` and the split getter at `main+2A2256C`. The getters scale only when they found the value and only for the two calls of the cascade builder. The wrappers are installed all together or not at all.

The install is refused with a log line if the main module is missing, if any of the three addresses has no dispatch slot, if compiling the writer fails, if the AOT function table is missing, or if the getter guards or recompiles fail.

## The shadow map resolution

The setting `shadow_map_resolution` scales the game's 1024 cascade shadow map to 2048 (`2.0x`) or 4096 (`4.0x`) at the next start. At the default `1.0x`, nothing is installed.

A host wrapper on the pool set-up at `main+2A8C3E8` makes the pool that holds the shadow map larger. A second wrapper on the size getter at `main+29EEBD0` scales the size only when the largest free range of that pool has room, and otherwise keeps 1024 with a log line. The guest call that reads the free range restores only the guest registers, because another host thread writes the poll flag of the same CPU state.

The install is refused with a log line if the main module is missing, if the pool set-up, the size getter or the range method has no dispatch slot or AOT function table, or if the pool guard or recompiles fail.

## The Shadow quality row

A Shadow quality dropdown at the top of the Shadows group sets `shadow_draw_distance`, `sharp_shadow_range` and `shadow_map_resolution` together. The presets are defined in `kShadowPresets` in `engine/src/nx/gpu/vk/menu_settings.cpp`.

| Preset | `shadow_draw_distance` | `sharp_shadow_range` | `shadow_map_resolution` |
| --- | --- | --- | --- |
| Original | `1.0` | `1.0` | `1.0x` |
| Medium | `2.0` | `1.0` | `2.0x` |
| High | `2.0` | `1.0` | `4.0x` |
| Ultra | `3.0` | `1.5` | `4.0x` |
| Max | `4.0` | `1.5` | `4.0x` |

The row stores nothing. It finds the matching preset from the three saved settings each time the menu draws, and shows Custom when none matches. It is locked when the command line holds any of the three settings. A change to `shadow_map_resolution` still applies at the next start.

## The log lines

All shadow wrapper log lines start with `arceus-shadow:`.

- Install lines report each installed wrapper group and its target addresses.
- Refusal lines (`WARN`) report `arceus-shadow: refused ...` with the missing module, slot, guard or compile failure.
- Pool and size lines report `arceus-shadow: shadow map pool old total ...`, `arceus-shadow: shadow map pool not ready: ...`, `arceus-shadow: shadow map size call: ...` and `arceus-shadow: largest free range returned pc ...`.

## Limits and open points

- Setting `shadow_map_resolution` to `4.0x` together with a high `render_resolution` makes very large shadow targets and needs more video memory.
- User runs in the Obsidian Fieldlands tested `cloud_shadow_distance` at `0.5`, `4.0` and `8.0`, and `shadow_draw_distance` and `sharp_shadow_range` by day. Other user runs tested `shadow_map_resolution` at `1.0x`, `2.0x` and `4.0x`, and a start with the values of the preset Max. No run crashed.
- Other areas and other times of day are not recorded for these settings.

## Current state

- All four settings and the Shadow quality preset row are in the code.
- `cloud_shadow_distance`, `shadow_draw_distance` and `sharp_shadow_range` default to `1.0` and apply live. `shadow_map_resolution` defaults to `1.0x` and applies at the next start.
