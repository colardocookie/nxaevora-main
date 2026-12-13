/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* The Anti-aliasing label of the Debug page and the performance overlay: the setting's own name, or the temporal
   pass's result for TAA. No ImGui, so the pure test builds it (tests/aa_label.c). */
#ifndef SNX_AA_LABEL_H
#define SNX_AA_LABEL_H

/* what vk_temporal_frame returns for the presented frame (temporal.c, vk.h) */
enum { AA_FRAME_OFF, AA_FRAME_PROBE, AA_FRAME_TAA_RAN, AA_FRAME_TAA_NOT_RUN };
/* why the pass did not run, when vk_temporal_frame returns AA_FRAME_TAA_NOT_RUN */
enum { AA_REASON_NONE, AA_REASON_VIEWPORT, AA_REASON_SCENE_UNKNOWN, AA_REASON_GATE_STOPPED };
/* the settings values of the Anti-aliasing row (arceus_graphics.h's ARCEUS_ANTI_ALIASING_*) */
enum { AA_SETTING_OFF = 0, AA_SETTING_FXAA, AA_SETTING_SMAA, AA_SETTING_TAA };

/* The label: the setting's name when it is not TAA and TAA is off; otherwise the pass's result. An active upscaler
   also turns TAA on, so the frame's result decides the text even for a setting that is not TAA. */
static inline const char* aa_label(int setting, int frame, int reason) {
    if (setting != AA_SETTING_TAA && frame == AA_FRAME_OFF)
        return setting == AA_SETTING_FXAA ? "FXAA" : setting == AA_SETTING_SMAA ? "SMAA" : "Off";
    if (frame == AA_FRAME_PROBE) return "TAA (probe)";
    if (frame == AA_FRAME_TAA_RAN) return "TAA";
    if (frame == AA_FRAME_OFF) return "TAA (off)";
    return reason == AA_REASON_VIEWPORT          ? "TAA (off: viewport)"
           : reason == AA_REASON_SCENE_UNKNOWN  ? "TAA (off: scene unknown)"
           : reason == AA_REASON_GATE_STOPPED   ? "TAA (off: gate stopped)"
                                                : "TAA (off)";
}

#endif
