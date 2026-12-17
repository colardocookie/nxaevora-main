/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* The Anti-aliasing label (src/nx/gpu/vk/aa_label.h): the setting's name when it is not TAA and TAA is off, and the
   temporal pass's result for TAA. An active upscaler turns TAA on, so a setting that is not TAA also shows the pass. */
#include "nx/gpu/vk/aa_label.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void same(const char* got, const char* want, const char* what) {
    if (strcmp(got, want)) {
        fprintf(stderr, "aa_label: FAILED: %s: got \"%s\", want \"%s\"\n", what, got, want);
        exit(1);
    }
}

int main(void) {
    same(aa_label(AA_SETTING_FXAA, AA_FRAME_OFF, AA_REASON_NONE), "FXAA", "the FXAA setting");
    same(aa_label(AA_SETTING_SMAA, AA_FRAME_OFF, AA_REASON_NONE), "SMAA", "the SMAA setting");
    same(aa_label(AA_SETTING_OFF, AA_FRAME_OFF, AA_REASON_NONE), "Off", "the Off setting");
    same(aa_label(AA_SETTING_TAA, AA_FRAME_TAA_RAN, AA_REASON_NONE), "TAA", "TAA ran");
    same(aa_label(AA_SETTING_TAA, AA_FRAME_PROBE, AA_REASON_NONE), "TAA (probe)", "the probe");
    same(aa_label(AA_SETTING_TAA, AA_FRAME_TAA_NOT_RUN, AA_REASON_VIEWPORT), "TAA (off: viewport)",
         "not run: the viewport");
    same(aa_label(AA_SETTING_TAA, AA_FRAME_TAA_NOT_RUN, AA_REASON_SCENE_UNKNOWN), "TAA (off: scene unknown)",
         "not run: the scene is not known");
    same(aa_label(AA_SETTING_TAA, AA_FRAME_TAA_NOT_RUN, AA_REASON_GATE_STOPPED), "TAA (off: gate stopped)",
         "not run: the gate stopped");
    same(aa_label(AA_SETTING_TAA, AA_FRAME_OFF, AA_REASON_NONE), "TAA (off)", "the TAA mode is off");
    same(aa_label(AA_SETTING_TAA, AA_FRAME_TAA_NOT_RUN, AA_REASON_NONE), "TAA (off)", "not run: no reason");
    same(aa_label(AA_SETTING_FXAA, AA_FRAME_PROBE, AA_REASON_NONE), "TAA (probe)", "the probe over FXAA");
    same(aa_label(AA_SETTING_SMAA, AA_FRAME_TAA_NOT_RUN, AA_REASON_VIEWPORT), "TAA (off: viewport)",
         "the viewport over SMAA");
    /* an active upscaler turns TAA on for a setting that is not TAA: the frame's result decides the text */
    same(aa_label(AA_SETTING_FXAA, AA_FRAME_TAA_RAN, AA_REASON_NONE), "TAA", "the upscaler's TAA ran");
    puts("aa_label: ok");
    return 0;
}
