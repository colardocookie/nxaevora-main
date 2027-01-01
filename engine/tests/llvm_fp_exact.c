/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* Compare emitted scalar and vector steps with the runtime helpers, including sticky FPSR flags. */
#include "llvm_steps.h"
#include <stdio.h>
#include <string.h>

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "%d: %s\n", __LINE__, #expr); return 1; } } while (0)

static const u32 words[] = {
    0x5ea1d820, 0x7ea1d820, 0x0ea1d820, 0x2ea1d820, 0x4ea1d820, 0x6ea1d820, /* estimates S, 2S, 4S */
    0x1e244020, 0x1e24c020, 0x1e254020, 0x1e25c020, /* FRINTN, P, M, Z */
    0x1e644020, 0x1e64c020, 0x1e654020, 0x1e65c020,
    0x1f020c20, 0x4e22cc20, 0x1f420c20, 0x4e62cc20, /* FMADD and FMLA */
    0x4e22fc20, 0x4ea2fc20, /* FRECPS and FRSQRTS */
    0xd53be020, 0xd53be040 /* CNTPCT and CNTVCT */
};
static u64 count;
static u64 ticks(void) { return ++count; }

static void put(V128* v, unsigned width, unsigned i, u64 bits) {
    if (width == 32) SNX_VSET_S(*v, i, bits);
    else SNX_VSET_D(*v, i, bits);
}

static int estimates(LlvmStep* step, CPU* c, CPU* ref) {
    /* Both edges of all 256 significand buckets at every exponent. Odd
       exponents address the first 128 square-root entries, even the next 256. */
    for (unsigned form = 0; form < 6; ++form) {
        unsigned lanes = 1u << (form / 2);
        int op = form & 1 ? SNX_FP_RSQRTE : SNX_FP_RECPE;
        for (unsigned bucket = 0; bucket < 65536; bucket += lanes) {
            for (unsigned edge = 0; edge < 2; ++edge) {
                V128 want = {0};
                c->fpsr = ref->fpsr = edge ? 0x8000000 : 0;
                for (unsigned i = 0; i < lanes; ++i) {
                    u32 x = ((bucket + i) << 15) | (edge ? 0x7fff : 0);
                    SNX_VSET_S(c->v[1], i, x);
                    SNX_VSET_S(want, i, snx_fp_unary(ref, x, 32, op));
                }
                CHECK(step[form](c) == 4);
                CHECK(!memcmp(&c->v[0], &want, sizeof(want)) && c->fpsr == ref->fpsr);
            }
        }
    }
    return 0;
}

static int edges(LlvmStep* step, CPU* c, CPU* ref) {
    static const u32 single[] = {0, 0x80000000, 1, 0x807fffff, 0x800000, 0x3f000000, 0xbfc00000, 0x40200000,
                                 0x7f7fffff, 0x7f800000, 0xff800000, 0x7fc00001, 0xff800001};
    static const u64 dbl[] = {0, 1ull << 63, 1, 0x800fffffffffffffull, 1ull << 52, 0x3fe0000000000000ull,
                              0xbff8000000000000ull, 0x4004000000000000ull, 0x7fefffffffffffffull,
                              0x7ff0000000000000ull, 0xfff0000000000000ull, 0x7ff8000000000001ull, 0xfff0000000000001ull};
    for (unsigned k = 0; k < 14; ++k) {
        unsigned width = k >= 10 ? 64 : 32, lanes = k < 6 ? 1u << (k / 2) : 1;
        for (unsigned j = 0; j < sizeof(single) / sizeof(*single); ++j) {
            V128 want = {0};
            ref->fpsr = c->fpsr = 0x10;
            for (unsigned i = 0; i < lanes; ++i) {
                u64 x = width == 64 ? dbl[j] : i ? 0x3f800000 : single[j];
                put(&c->v[1], width, i, x);
                u64 y = k < 6 ? snx_fp_unary(ref, x, 32, k & 1 ? SNX_FP_RSQRTE : SNX_FP_RECPE)
                              : snx_fp_round(ref, x, width, (k - 6) % 4, 0);
                put(&want, width, i, y);
            }
            CHECK(step[k](c) == 4);
            CHECK(!memcmp(&c->v[0], &want, sizeof(want)) && c->fpsr == ref->fpsr);
        }
    }
    return 0;
}

static int fused(LlvmStep* step, CPU* c, CPU* ref) {
    for (unsigned k = 14; k < 20; ++k) {
        unsigned width = k == 16 || k == 17 ? 64 : 32;
        unsigned lanes = k == 14 || k == 16 ? 1 : 128 / width;
        u64 one = width == 32 ? 0x3f800000 : 0x3ff0000000000000ull;
        u64 sign = 1ull << (width - 1), min = 1ull << (width == 32 ? 23 : 52);
        /* The third case has a normal addend but a tiny nonzero residual. */
        const u64 cases[][3] = {{sign | one, one, one}, {sign | min, min, one},
                                {sign | min, min + 1, one - 2}, {0, 1, 1}, {0, 0, one}, {0, one, one + 1}};
        for (unsigned j = 0; j < sizeof(cases) / sizeof(*cases); ++j) {
            V128 want = {0};
            u64 a = cases[j][0], n = cases[j][1], m = cases[j][2];
            c->fpsr = ref->fpsr = 0x10;
            for (unsigned i = 0; i < lanes; ++i) {
                put(&c->v[0], width, i, a);
                put(&c->v[1], width, i, n);
                put(&c->v[2], width, i, m);
                put(&c->v[3], width, i, a);
                u64 y = k < 18 ? snx_fp_fma(ref, a, n, m, width)
                               : snx_fp_binary(ref, n, m, width, k == 18 ? SNX_FP_RECPS : SNX_FP_RSQRTS);
                put(&want, width, i, y);
            }
            CHECK(step[k](c) == 4);
            CHECK(!memcmp(&c->v[0], &want, sizeof(want)) && c->fpsr == ref->fpsr);
        }
    }
    return 0;
}

int main(void) {
    LlvmSteps s;
    CPU c = {0}, ref = {0};
    RtAPI rt = {0};
    char error[1024];
    CHECK(!llvm_steps_begin(&s, 1, 0, error, sizeof(error)));
    for (unsigned i = 0; i < sizeof(words) / sizeof(*words); ++i) llvm_steps_add(&s, words[i], 0, 0);
    CHECK(LLVMGetNamedGlobal(s.ir->mod, "snx_rsqrte8") && LLVMGetNamedGlobal(s.ir->mod, "snx_recpe8"));
    CHECK(!LLVMGetNamedFunction(s.ir->mod, "snx_mrs"));
    LLVMValueRef clock_fn = LLVMGetNamedFunction(s.ir->mod, "snx_ticks");
    CHECK(clock_fn && LLVMGetStringAttributeAtIndex(clock_fn, LLVMAttributeFunctionIndex, "snx-noregs", 10));
    if (llvm_steps_load(&s, error, sizeof(error))) {
        fprintf(stderr, "%s\n", error);
        return 1;
    }
    count = 1ull << 48;
    for (unsigned k = 20; k < 22; ++k) {
        c.rt = NULL;
        c.x[0] = 123;
        CHECK(s.steps[k](&c) == 4 && !c.x[0]);
        c.rt = &rt;
        rt.ticks = NULL;
        CHECK(s.steps[k](&c) == 4 && !c.x[0]);
        rt.ticks = ticks;
        u64 before = count;
        CHECK(s.steps[k](&c) == 4 && c.x[0] == before + 1 && count == before + 1);
    }
    for (unsigned mode = 0; mode < 64; ++mode) {
        c.fpcr = ref.fpcr = ((mode & 31) << 22) | ((mode >> 5) << 19); /* rounding, FZ, DN, AHP, FZ16 */
        CHECK(!estimates(s.steps, &c, &ref));
        CHECK(!edges(s.steps, &c, &ref));
        CHECK(!fused(s.steps, &c, &ref));
    }
    llvm_steps_end(&s);
    return 0;
}
