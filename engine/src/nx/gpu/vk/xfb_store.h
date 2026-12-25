/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#ifndef SNX_XFB_STORE_H
#define SNX_XFB_STORE_H
#include "nx/gpu/shader/shader.h"

static inline int xs_declared(const ShXfb* key, u32 b) { return key->count[b] && key->stride[b] >= 4; }

/* The same limit for the shader's bounds check and for holding a complete capture. */
static inline u32 xs_slots(const ShXfb* key, u32 b, u64 size) {
    const u64 need = 4ull * key->count[b];
    return !xs_declared(key, b) || size < need ? 0 : (u32)((size - need) / key->stride[b] + 1);
}
#endif
