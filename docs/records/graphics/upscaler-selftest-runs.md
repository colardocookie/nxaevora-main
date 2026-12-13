<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright 2026 the NXAevora contributors -->

# Upscaler self-test runs

This record keeps the history of the upscaler self-test's single runs. It is not a specification: what the self-test
checks is in [ai-upscaling.md](../../dev/engine/ai-upscaling.md), "The upscaler's self-test". This file is kept as
history and can be out of date.

## FSR

- Cases 1 to 7 ran once on a device, with FSR 3.1.6, in an earlier state of the test. They failed on the jitter's
  margin of cases 1 and 2, on case 4's error and on the missing validation layer.
- The edge case has been built and has not run. It is in `engine/src/nx/gpu/vk/upscaler_selftest.c` (`edge_case`).
- OPEN: another statement says the result is FAIL because the edge case's budgets and case 4's comparison with a
  plainly scaled frame are not met. The code's startup line says the same
  (`engine/src/nx/gpu/vk/temporal.c:3942`), and its self-test result line keeps the case in the code. The code cannot
  decide whether the edge case ran: the two statements disagree, and this record keeps both.

## XeSS

- The self-test ran at Vulkan 1.3, with DLSS's integration matrix (the native suites, 1/2 and 2/3, the sign protocol)
  and case 2's sign variants, logged.
- Its result was PASS with case 7 silent (report 20261116-040400-report-605f2d).

## DLSS

- The self-test runs the DL1 integration matrix and judges no quality. Its result is FAIL with one known library
  deviation alone: the reset at 1/2 in performance mode (`engine/src/nx/gpu/vk/upscaler_selftest.c:2151`,
  `:2911`; `engine/src/nx/gpu/vk/temporal.c:3939`).
  Correction, 2026-12-13: the known deviation is the reset with preset M, in every suite, and not the reset at 1/2
  alone. The runs of 2026-12-13 are in the section below. Before the self-test gave NGX the game's preset, its 2/3 suite
  ran with preset K and was exact.
- No report number is recorded for this run.

## DLSS, runs of 2026-12-13

These runs used DLSS 310.9.16 on an RTX 2060 SUPER. The rule of the known deviation is in
[ai-upscaling.md](../../dev/engine/ai-upscaling.md), in the DLSS part.

- Run A, with preset K (the default): the overall line was `DL1 integration checks, quality unassessed: PASS`, with no
  FAIL. The sign protocol at (+1, +1) passed. The reset at 2/3 up, against a fresh context, was 0.000786.
- Run B, with preset M (`SNX_ARCEUS_DLSS_PRESET=m`), in its final state: the overall line was `FAIL, with 1 known
  library deviation alone (the reset with preset M, 6 lines)`. The six FAIL lines are the reset suites at 1/2 up and
  down (0.005978) and at 2/3 up (0.005015), each at the far plane 5000 and at infinity. The budget is 0.005. The control
  without the reset flag is 0.041 to 0.043, so the reset improves. The sign protocol at 1/2 passed with (+1, +1), and
  case 7 had no validation message and passed.
- With preset M at native size, the reset leaves 0.003862 and 0.004223, under the budget. Native did not fail in run B.
- The cause: the 2/3 suite runs in Quality mode, whose library default is preset K. Before the self-test gave the game's
  preset, 2/3 ran with preset K and was exact. The game's preset now goes to every mode, so with preset M every suite
  shows the M reset behaviour.
- An earlier run, before the self-test gave NGX the game's preset, had the driver's DLSS override on (`Using DRS Overridden Preset K`). Its reset at 1/2 was
  0.000927 and passed. Runs without the override give 0.005978 at 1/2 with preset M.
- No report number is recorded for these runs.

## What was built and not run

- The FSR edge case is built and, by one statement above, has not run. The other statement says its budgets failed.
  The point is open.
