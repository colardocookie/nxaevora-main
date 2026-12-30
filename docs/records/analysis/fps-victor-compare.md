<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright 2026 the NXAevora contributors -->

# Frame rate comparison: NXAevora and PokeLA-Victor

Subject: why the sustained frame rate of NXAevora differs from PokeLA-Victor in Jubilife Village. Data: code
analysis of both ports and the measurement runs of 2026-12-30.

## The question

PokeLA-Victor sustains `60.0 FPS` in Jubilife Village at `2560x1440`, while NXAevora sustains `29-30 FPS` at the same
internal resolution. The goal is to separate architectural causes from default settings.

## Code-analysis causes

The code analysis ranks five causes in order of expected impact. Both external projects (PokeLA-Victor and its
PokeL-ARecomp base) are MIT licensed.

1. Renderer vertex and transform-feedback data path. PokeLA-Victor imports the guest heap zero-copy with
   `VK_EXT_external_memory_host`, keeps a device-local vertex cache, and uses a `128 MB` transform-feedback mirror
   (its own comment reports `51.8` to `57.2 FPS` from the mirror). NXAevora runs per-draw `buf_get` checks and copies,
   has no external host memory, and has no page traps on Windows, so results land at the fence.
2. Memory model. PokeLA-Victor uses guest addresses equal to host addresses with `GetWriteWatch` tracking. NXAevora
   runs GMMU runs and copies.
3. Front end. PokeLA-Victor translates NVN to Vulkan directly. NXAevora replays NVN through Maxwell methods.
4. Recompiler and JIT. PokeLA-Victor uses AOT C compiled with `-O1` and has no JIT. NXAevora uses LLVM AOT with a
   JIT fallback and has `62` `jit_code_changed` sites in the Arceus timing layer.
5. Settings. PokeLA-Victor defaults to vsync off (mailbox), and the measured run used its true 60 FPS mode (`fps60=1`
   with present interval `1`). NXAevora defaults to vsync FIFO, `fps_limit=game`, and swap interval `2`, which caps
   the game at `30 FPS`. Resolution and upscaler defaults also differ.

## Measurement

### Method

Both ports were run on 2026-12-30 on a Jubilife Village walk at `2560x1440`. PokeLA-Victor ran in true 60 FPS mode
(`fps60=1`, present interval `1`, vsync off mailbox, `128 MB` transform-feedback mirror on). NXAevora ran at internal `2560x1440` with the default frame limit `fps_limit=game` (the game's own pace: the game asks for swap interval `2`, which paces the game at 30 FPS), perf experiment level 2 and XFB hold off. A contrast run on NXAevora with the transform-feedback
hold disabled gave no FPS gain, so that hold is not the bottleneck.

### Comparison

| Metric | PokeLA-Victor | NXAevora |
| --- | --- | --- |
| Sustained frame rate | `60.0 FPS` (dips to `54-59 FPS` in densest views) | `29-30 FPS` (frame period `33.7 ms`) |
| Wait or sync time | Blocked time avg `0.5 ms`, GPU wait `0.4-0.7 ms` | `19.2 ms` avg in `nvnSyncWait` (`h_sync_wait`, `engine/src/nx/gpu/nvn/nvn_native.c`) |
| CPU and draw breakdown | Game CPU `1.9 ms`, render-thread CPU `7.4-9.2 ms` | `step_bufs` `8.8 ms`, `step_draw` `22.1 ms` |
| GPU time | `6-12 ms` | Not separated in this run |
| Draws per frame | `467-2880` (mostly `900-1900`) | About `1425` |
| In-game hitches | Max about `104 ms` | `50-95 ms` (earlier run), up to `224 ms` near village entry |

### Reading

The measurement supports causes 1 to 3. The PokeLA-Victor memory and data path (zero-copy host import, device-local
vertex cache, and transform-feedback mirror) keeps the game's own sync waits cheap. The measurement shows where the NXAevora frame time goes: about `19 ms` per frame inside the game's own `nvnSyncWait` handler `h_sync_wait`, which captures the full call, including a wait for a frame post or a syncpoint. Which mechanism inside that wait costs the time is not isolated by this measurement. The GMMU copies and the per-draw buffer checks (causes 1 and 2) are hypotheses for it, from the code analysis, not from an isolated measurement.

## Caveats

Three caveats apply to this comparison. Each port has one run in this comparison. The walk course varies between runs.
The two wait metrics measure different layers: the PokeLA-Victor pacer's blocked time versus the NXAevora time inside
the `nvnSyncWait` handler, so they are related but not identical metrics.

## Deferred hitch note

The hitch mechanism investigation is deferred until the Asagiri renderer completion (user decision 2026-12-30) and
restarts only if the same symptoms reproduce in the NVN-to-Vulkan path. The baseline is recorded on both sides:
PokeLA-Victor in-game hitches max about `104 ms`, and NXAevora hitches are `50-95 ms` and up to `224 ms` near the
village entry.
