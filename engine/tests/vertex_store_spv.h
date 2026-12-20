/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* XS-1's T1 shaders (vertex_store.vert, plain and BIG), which the build makes with glslang (cmake/glsl.cmake) */
#ifndef SNX_TEST_VERTEX_STORE_SPV_H
#define SNX_TEST_VERTEX_STORE_SPV_H
#include "common/cpu/aarch64/cpu.h"

extern const u32 vertex_store_spv[];
extern const u64 vertex_store_spv_size; /* in bytes */
extern const u32 vertex_store_big_spv[];
extern const u64 vertex_store_big_spv_size;
#endif
