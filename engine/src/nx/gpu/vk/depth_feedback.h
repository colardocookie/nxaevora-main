/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#pragma once
#include <stdint.h>

enum { VK_FB_COLOR_MASK = 0xFFu, VK_FB_DEPTH_BIT = 1u << 8 };

static inline int vk_depth_fb_parse(const char* value, int* bad) {
    if (bad) *bad = 0;
    if (!value || !*value || (value[0] == '0' && !value[1])) return 0;
    if ((value[0] == '1' || value[0] == '2') && !value[1]) return value[0] - '0';
    if (bad) *bad = 1;
    return 0;
}

/* These are the two KEEP encodings recognized by stencil_op in render.c. */
static inline int vk_stencil_op_is_keep(uint32_t raw) { return raw == 1u || raw == 0x1E00u; }

static inline int vk_stencil_face_writes(uint32_t write_mask, uint32_t fail_op, uint32_t zfail_op, uint32_t pass_op) {
    if ((write_mask & 0xFFu) == 0) return 0;
    return !vk_stencil_op_is_keep(fail_op) || !vk_stencil_op_is_keep(zfail_op) || !vk_stencil_op_is_keep(pass_op);
}

/* Mode zero keeps the legacy mask-only test. Single-sided stencil mirrors the front state. */
static inline int vk_depth_stencil_writes(int mode, int has_stencil, uint32_t stencil_en, uint32_t two_face,
                                          uint32_t f_mask, uint32_t f_fail, uint32_t f_zfail, uint32_t f_pass,
                                          uint32_t b_mask, uint32_t b_fail, uint32_t b_zfail, uint32_t b_pass) {
    if (!has_stencil || !stencil_en) return 0;
    if (mode < 1) return ((f_mask & 0xFFu) != 0) || (two_face && ((b_mask & 0xFFu) != 0));
    if (vk_stencil_face_writes(f_mask, f_fail, f_zfail, f_pass)) return 1;
    if (two_face && vk_stencil_face_writes(b_mask, b_fail, b_zfail, b_pass)) return 1;
    return 0;
}

/* Returns 1 when a fragment draw sampling zt while depth/stencil writes are active can use an in-place
   depth/stencil feedback loop instead of vk_rt_snapshot(). */
static inline int vk_depth_fb_can_loop(int mode, int has_feedback, int is_fs, int is_zt, int depth_ro,
                                       int surf_defined, int can_feedback, int is_member) {
    return mode >= 2 && has_feedback && is_fs && is_zt && !depth_ro && surf_defined && can_feedback && !is_member;
}

/* 2-bit pipeline feedback key for devices without VK_EXT_attachment_feedback_loop_dynamic_state:
   bit 0 = color feedback loop, bit 1 = depth/stencil feedback loop. */
static inline uint32_t vk_depth_fb_pipe_key(uint32_t fb, int has_feedback_dynamic) {
    if (has_feedback_dynamic) return 0;
    return ((fb & VK_FB_COLOR_MASK) ? 1u : 0u) | ((fb & VK_FB_DEPTH_BIT) ? 2u : 0u);
}

/* Vulkan aspect values are checked against the driver headers in render.c. */
static inline uint32_t vk_depth_fb_aspects(uint32_t fb, int zt_has_stencil) {
    uint32_t a = 0;
    if (fb & VK_FB_COLOR_MASK) a |= 1u; /* VK_IMAGE_ASPECT_COLOR_BIT */
    if (fb & VK_FB_DEPTH_BIT) {
        a |= 2u; /* VK_IMAGE_ASPECT_DEPTH_BIT */
        if (zt_has_stencil) a |= 4u; /* VK_IMAGE_ASPECT_STENCIL_BIT */
    }
    return a;
}

/* A memory barrier orders all slots of the specified attachment class. Retain hazards of the other class. */
static inline uint32_t vk_depth_fb_ordered(uint32_t hazard) {
    return ((hazard & VK_FB_COLOR_MASK) ? VK_FB_COLOR_MASK : 0u) | (hazard & VK_FB_DEPTH_BIT);
}
