/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#pragma once
#include <stdint.h>

enum {
    VK_PRESENT_WAIT_CLEAR = 0, /* VK_PIPELINE_STAGE_2_CLEAR_BIT */
    VK_PRESENT_WAIT_BLIT  = 1, /* VK_PIPELINE_STAGE_2_BLIT_BIT */
    VK_PRESENT_WAIT_COLOR = 2  /* VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT */
};

static inline int vk_present_fast_parse(const char* value, int* bad) {
    if (bad) *bad = 0;
    if (!value || !*value || (value[0] == '0' && !value[1])) return 0;
    if ((value[0] == '1' || value[0] == '2') && !value[1]) return value[0] - '0';
    if (bad) *bad = 1;
    return 0;
}

static inline int vk_present_full_cover(int has_src, uint32_t fw, uint32_t fh,
                                        int32_t dx, int32_t dy, uint32_t dw, uint32_t dh,
                                        uint32_t sc_w, uint32_t sc_h) {
    return has_src && fw && fh && dx == 0 && dy == 0 && dw == sc_w && dh == sc_h;
}

static inline int vk_present_fast_skip_clear(int mode, int full_cover, int scaled) {
    return mode >= 1 && full_cover && !scaled;
}

/* Mode 2 single-pass TBDR merge eligibility:
   Works for both full_cover (LOAD_OP_DONT_CARE) and letterboxed (LOAD_OP_CLEAR black).
   Requires matching sRGB encoding, non-integer color source, single-layer non-group image (when sampling src directly),
   bilinear mode (!scaled), engine menu inactive, and valid swapchain view + pipeline. */
static inline int vk_present_fast_use_merge(int mode, int has_src, uint32_t fw, uint32_t fh, int scaled,
                                            int srgb_match, int src_color_ok, int menu_active,
                                            int sc_view_ok, int pipe_ok) {
    return mode >= 2 && has_src && fw && fh && !scaled && srgb_match && src_color_ok && !menu_active &&
           sc_view_ok && pipe_ok;
}

static inline int vk_present_wait_stage_kind(int use_merge, int skip_clear) {
    if (use_merge) return VK_PRESENT_WAIT_COLOR;
    if (skip_clear) return VK_PRESENT_WAIT_BLIT;
    return VK_PRESENT_WAIT_CLEAR;
}
