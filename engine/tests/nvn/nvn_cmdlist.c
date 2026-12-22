/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* The host's NVN command lists (gpu/nvn/nvn_cmdlist.c): the op list, the handles of published lists, the references that
   keep a list alive, the release of the lists that CALL ops name, and the owner of a command buffer record. */
#include "nx/gpu/nvn/nvn_cmdlist.h"
#include <stdio.h>
#include <string.h>

static int failures;
#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
            failures++;                                                      \
        }                                                                    \
    } while (0)

static void test_append_next(void) {
    CHECK(sizeof(NvnOpHeader) == 16u);
    NvnOpList l = {0};
    NvnOpBarrier barrier = {0x1234, 0};
    NvnOpViewport viewport = {3, 1.5f, 2.5f, 640.0f, 360.0f};
    uint8_t odd[5] = {1, 2, 3, 4, 5};
    CHECK(nvn_oplist_append(&l, NVN_OP_BARRIER, &barrier, sizeof barrier, 0));
    CHECK(nvn_oplist_append(&l, NVN_OP_SET_VIEWPORT, &viewport, sizeof viewport, 0));
    CHECK(nvn_oplist_append(&l, NVN_OP_CALL, odd, sizeof odd, 0)); /* padded to 8 */
    CHECK(nvn_oplist_append(&l, NVN_OP_BARRIER, NULL, 0, 0));      /* no payload */
    CHECK(l.ops == 4);
    CHECK(l.used == 4u * sizeof(NvnOpHeader) + 8u + 24u + 8u);

    size_t pos = 0;
    NvnOpHeader h;
    const void* p;
    CHECK(nvn_oplist_next(&l, &pos, &h, &p) && h.code == NVN_OP_BARRIER && h.bytes == sizeof barrier);
    CHECK(h.raw_bytes == sizeof barrier && h.native_bytes == 0);
    CHECK(((const NvnOpBarrier*)p)->bits == 0x1234);
    CHECK(nvn_oplist_next(&l, &pos, &h, &p) && h.code == NVN_OP_SET_VIEWPORT && h.bytes == 24);
    CHECK(h.raw_bytes == sizeof viewport && h.native_bytes == 0);
    CHECK(((const NvnOpViewport*)p)->index == 3 && ((const NvnOpViewport*)p)->height == 360.0f);
    CHECK(nvn_oplist_next(&l, &pos, &h, &p) && h.code == NVN_OP_CALL && h.bytes == 8);
    CHECK(h.raw_bytes == sizeof odd && h.native_bytes == 0);
    CHECK(!memcmp(p, odd, 5) && ((const uint8_t*)p)[5] == 0 && ((const uint8_t*)p)[7] == 0);
    CHECK(nvn_oplist_next(&l, &pos, &h, &p) && h.code == NVN_OP_BARRIER && h.bytes == 0);
    CHECK(h.raw_bytes == 0 && h.native_bytes == 0);
    CHECK(!nvn_oplist_next(&l, &pos, &h, &p) && pos == l.used);
    nvn_oplist_free(&l);
    CHECK(!l.data && !l.used && !l.ops);
}

static void test_append_refused(void) {
    NvnOpList l = {0};
    uint8_t big[NVN_OP_MAX_PAYLOAD + 8] = {0};
    CHECK(NVN_OP_MAX_PAYLOAD == 2048u);
    CHECK(!nvn_oplist_append(&l, NVN_OP_NONE, big, 8, 0));
    CHECK(!nvn_oplist_append(&l, NVN_OP_COUNT, big, 8, 0));
    CHECK(!nvn_oplist_append(&l, NVN_OP_BARRIER, big, NVN_OP_MAX_PAYLOAD + 1, 0));
    CHECK(!nvn_oplist_append(&l, NVN_OP_BARRIER, big, 1, NVN_OP_MAX_PAYLOAD));
    CHECK(!nvn_oplist_append(&l, NVN_OP_BARRIER, big, NVN_OP_MAX_PAYLOAD, 1));
    CHECK(!nvn_oplist_append(&l, NVN_OP_BARRIER, NULL, 8, 0));
    CHECK(!nvn_oplist_append(&l, NVN_OP_BARRIER, NULL, 0, 8));
    CHECK(l.ops == 0 && l.used == 0);
    CHECK(nvn_oplist_append(&l, NVN_OP_BARRIER, big, NVN_OP_MAX_PAYLOAD, 0));
    CHECK(nvn_oplist_append(&l, NVN_OP_BARRIER, big, NVN_OP_MAX_PAYLOAD - 8u, 8u));
    CHECK(l.ops == 2);
    nvn_oplist_free(&l);
}

static void test_native_block(void) {
    NvnOpList l = {0};
    struct {
        NvnOpBarrier raw;
        uint32_t native[2];
    } op = {{0x1234u, 0u}, {0xA5A5A5A5u, 0x5A5A5A5Au}};
    const uint32_t raw_bytes = (uint32_t)sizeof op.raw;
    const uint32_t native_bytes = (uint32_t)sizeof op.native;
    CHECK(nvn_oplist_append(&l, NVN_OP_BARRIER, &op, raw_bytes, native_bytes));
    CHECK(l.used == sizeof(NvnOpHeader) + raw_bytes + native_bytes);
    size_t pos = 0;
    NvnOpHeader h;
    const void* p;
    CHECK(nvn_oplist_next(&l, &pos, &h, &p));
    CHECK(h.code == NVN_OP_BARRIER && h.bytes == raw_bytes + native_bytes);
    CHECK(h.raw_bytes == raw_bytes && h.native_bytes == native_bytes);
    CHECK(pos == sizeof(NvnOpHeader) + h.bytes && pos == l.used);
    CHECK((const uint8_t*)p == l.data + sizeof(NvnOpHeader));
    const NvnOpBarrier* got = p;
    CHECK(got->bits == 0x1234u && got->reserved == 0u);
    const uint32_t* native = (const uint32_t*)((const uint8_t*)p + h.raw_bytes);
    CHECK(native[0] == 0xA5A5A5A5u && native[1] == 0x5A5A5A5Au);
    CHECK(!nvn_oplist_next(&l, &pos, &h, &p));
    nvn_oplist_free(&l);
}

static void test_header_alignment(void) {
    NvnOpList l = {0};
    uint8_t payload[7] = {1, 2, 3, 4, 5, 6, 7};
    CHECK(nvn_oplist_append(&l, NVN_OP_BARRIER, payload, 5u, 2u));
    CHECK(l.used == sizeof(NvnOpHeader) + 8u);
    size_t pos = 0;
    NvnOpHeader h;
    const void* p;
    CHECK(nvn_oplist_next(&l, &pos, &h, &p));
    CHECK(h.bytes == 8u && h.raw_bytes == 5u && h.native_bytes == 2u);
    CHECK((const uint8_t*)p == l.data + sizeof(NvnOpHeader));
    CHECK(((const uint8_t*)p)[0] == 1u && ((const uint8_t*)p)[4] == 5u);
    CHECK(((const uint8_t*)p)[5] == 6u && ((const uint8_t*)p)[6] == 7u && ((const uint8_t*)p)[7] == 0u);
    CHECK(pos == sizeof(NvnOpHeader) + 8u && pos == l.used);
    CHECK(!nvn_oplist_next(&l, &pos, &h, &p));
    nvn_oplist_free(&l);
}

static void test_bind_texture(void) {
    NvnOpList l = {0};
    NvnOpBindTexture bind = {2, 7, 0x100000004ull, 0};
    CHECK(nvn_oplist_append(&l, NVN_OP_BIND_TEXTURE, &bind, sizeof bind, 0));
    CHECK(l.ops == 1);
    size_t pos = 0;
    NvnOpHeader h;
    const void* p;
    CHECK(nvn_oplist_next(&l, &pos, &h, &p) && h.code == NVN_OP_BIND_TEXTURE && h.bytes == sizeof bind);
    CHECK(((const NvnOpBindTexture*)p)->stage == 2 && ((const NvnOpBindTexture*)p)->slot == 7);
    CHECK(((const NvnOpBindTexture*)p)->handle == 0x100000004ull);
    nvn_oplist_free(&l);
}

static void test_bind_buffer(void) {
    NvnOpList l = {0};
    NvnOpBindBuffer bind = {NVN_BIND_STORAGE, 1, 9, 0, 0x400000000ull, 0x1234};
    CHECK(nvn_oplist_append(&l, NVN_OP_BIND_BUFFER, &bind, sizeof bind, 0));
    CHECK(l.ops == 1);
    size_t pos = 0;
    NvnOpHeader h;
    const void* p;
    CHECK(nvn_oplist_next(&l, &pos, &h, &p) && h.code == NVN_OP_BIND_BUFFER && h.bytes == sizeof bind);
    const NvnOpBindBuffer* got = p;
    CHECK(got->kind == NVN_BIND_STORAGE && got->stage == 1 && got->slot == 9);
    CHECK(got->addr == 0x400000000ull && got->size == 0x1234);
    nvn_oplist_free(&l);
}

static void test_bind_state(void) {
    NvnOpList l = {0};
    NvnOpBindState bind = {NVN_STATE_MULTISAMPLE, 5, {5, 0x88888888u, 0x88888888u, 0x88888888u, 0x88888888u}};
    CHECK(nvn_oplist_append(&l, NVN_OP_BIND_STATE, &bind, sizeof bind, 0));
    CHECK(l.ops == 1);
    size_t pos = 0;
    NvnOpHeader h;
    const void* p;
    CHECK(nvn_oplist_next(&l, &pos, &h, &p) && h.code == NVN_OP_BIND_STATE && h.bytes == 32u);
    const NvnOpBindState* got = p;
    CHECK(got->kind == NVN_STATE_MULTISAMPLE && got->words == 5);
    CHECK(got->w[0] == 5 && got->w[1] == 0x88888888u && got->w[4] == 0x88888888u);
    nvn_oplist_free(&l);
}

static void test_draw_path_ops(void) {
    CHECK(NVN_OP_DRAW > NVN_OP_BIND_STATE && NVN_OP_SET_RASTER < NVN_OP_COUNT);
    NvnOpList l = {0};
    NvnOpDraw draw = {NVN_DRAW_ELEMENTS_INSTANCED, 4, 1, 36, 0x400001000ull, 0, 7, 2, 3};
    NvnOpDispatch dispatch = {8, 4, 2, 0};
    NvnOpBindProgram program = {.program = 0x400002000ull, .stage_mask = 0x21u, .set_ns = 0x123456789abcdef0ull};
    NvnOpRaster raster = {NVN_RASTER_LINE_WIDTH, {0x40000000u, 0, 0}};
    CHECK(nvn_oplist_append(&l, NVN_OP_DRAW, &draw, sizeof draw, 0));
    CHECK(nvn_oplist_append(&l, NVN_OP_DISPATCH, &dispatch, sizeof dispatch, 0));
    CHECK(nvn_oplist_append(&l, NVN_OP_BIND_PROGRAM, &program, sizeof program, 0));
    CHECK(nvn_oplist_append(&l, NVN_OP_SET_RASTER, &raster, sizeof raster, 0));
    CHECK(l.ops == 4);

    size_t pos = 0;
    NvnOpHeader h;
    const void* p;
    CHECK(nvn_oplist_next(&l, &pos, &h, &p) && h.code == NVN_OP_DRAW && h.bytes == 40u);
    const NvnOpDraw* got_draw = p;
    CHECK(got_draw->kind == NVN_DRAW_ELEMENTS_INSTANCED && got_draw->mode == 4 && got_draw->type == 1);
    CHECK(got_draw->count == 36 && got_draw->address == 0x400001000ull);
    CHECK(got_draw->first == 0 && got_draw->base_vertex == 7);
    CHECK(got_draw->base_instance == 2 && got_draw->instances == 3);

    CHECK(nvn_oplist_next(&l, &pos, &h, &p) && h.code == NVN_OP_DISPATCH && h.bytes == 16u);
    const NvnOpDispatch* got_dispatch = p;
    CHECK(got_dispatch->x == 8 && got_dispatch->y == 4 && got_dispatch->z == 2 && got_dispatch->reserved == 0);

    CHECK(nvn_oplist_next(&l, &pos, &h, &p) && h.code == NVN_OP_BIND_PROGRAM && h.bytes == 744u);
    const NvnOpBindProgram* got_program = p;
    CHECK(got_program->program == 0x400002000ull && got_program->stage_mask == 0x21u);
    CHECK(got_program->set_ns == 0x123456789abcdef0ull);
    CHECK(got_program->program_mask == 0u && got_program->word_count == 0u && got_program->words[0] == 0u);

    CHECK(nvn_oplist_next(&l, &pos, &h, &p) && h.code == NVN_OP_SET_RASTER && h.bytes == 16u);
    const NvnOpRaster* got_raster = p;
    CHECK(got_raster->which == NVN_RASTER_LINE_WIDTH && got_raster->w[0] == 0x40000000u && got_raster->w[2] == 0);
    CHECK(!nvn_oplist_next(&l, &pos, &h, &p));
    nvn_oplist_free(&l);
}

static void test_vertex_state_and_depth_ops(void) {
    CHECK(NVN_OP_BIND_VERTEX_ATTRIB > NVN_OP_SET_RASTER && NVN_OP_SET_DEPTH_RANGE < NVN_OP_COUNT);
    NvnOpList l = {0};
    NvnOpBindVertexAttrib attrib;
    memset(&attrib, 0, sizeof attrib);
    attrib.count = 2;
    attrib.w[0] = 0x04400040u;
    attrib.w[1] = 0x00000025u;
    NvnOpBindVertexStream stream;
    memset(&stream, 0, sizeof stream);
    stream.count = 2;
    stream.stride[0] = 0x123u;
    stream.stride[1] = 0x456u;
    stream.divisor[1] = 3;
    NvnOpDepthRange depth = {5, 1, 0x3E800000u, 0x3F000000u};
    CHECK(nvn_oplist_append(&l, NVN_OP_BIND_VERTEX_ATTRIB, &attrib, sizeof attrib, 0));
    CHECK(nvn_oplist_append(&l, NVN_OP_BIND_VERTEX_STREAM, &stream, sizeof stream, 0));
    CHECK(nvn_oplist_append(&l, NVN_OP_SET_DEPTH_RANGE, &depth, sizeof depth, 0));
    CHECK(l.ops == 3);

    size_t pos = 0;
    NvnOpHeader h;
    const void* p;
    CHECK(nvn_oplist_next(&l, &pos, &h, &p) && h.code == NVN_OP_BIND_VERTEX_ATTRIB && h.bytes == 72u);
    const NvnOpBindVertexAttrib* got_attrib = p;
    CHECK(got_attrib->count == 2 && got_attrib->w[0] == 0x04400040u && got_attrib->w[1] == 0x00000025u);
    CHECK(got_attrib->w[2] == 0);

    CHECK(nvn_oplist_next(&l, &pos, &h, &p) && h.code == NVN_OP_BIND_VERTEX_STREAM && h.bytes == 136u);
    const NvnOpBindVertexStream* got_stream = p;
    CHECK(got_stream->count == 2 && got_stream->stride[0] == 0x123u && got_stream->stride[1] == 0x456u);
    CHECK(got_stream->divisor[0] == 0 && got_stream->divisor[1] == 3 && got_stream->stride[2] == 0);

    CHECK(nvn_oplist_next(&l, &pos, &h, &p) && h.code == NVN_OP_SET_DEPTH_RANGE && h.bytes == 16u);
    const NvnOpDepthRange* got_depth = p;
    CHECK(got_depth->index == 5 && got_depth->depth_mode == 1);
    CHECK(got_depth->near_bits == 0x3E800000u && got_depth->far_bits == 0x3F000000u);
    CHECK(!nvn_oplist_next(&l, &pos, &h, &p));
    nvn_oplist_free(&l);
}

static void test_gpu_ops(void) {
    CHECK(NVN_OP_CLEAR_DEPTH_STENCIL > NVN_OP_SET_DEPTH_RANGE);
    CHECK(NVN_OP_BIND_IMAGE < NVN_OP_COUNT);
    NvnOpList l = {0};
    NvnOpClearDepthStencil ds = {0x3F800000u, 1u, 0x2Au, 0xFFu};
    NvnOpClearTexture clear;
    memset(&clear, 0, sizeof clear);
    clear.target.texture = 0x400001000ull;
    clear.target.generation = 3;
    clear.target.has_view = 1;
    clear.target.view.base_level = 2;
    clear.target.view.base_layer = 4;
    clear.kind = NVN_CLEAR_KIND_INT;
    clear.mask = 0xFu;
    for (uint32_t i = 0; i < 6; i++) clear.region[i] = 10u + i;
    for (uint32_t i = 0; i < 4; i++) clear.color[i] = 0x100u + i;
    NvnOpCopyTexture copy;
    memset(&copy, 0, sizeof copy);
    copy.dst.texture = 0x400002000ull;
    copy.dst.generation = 4;
    copy.dst.has_view = 1;
    copy.dst.view.base_level = 1;
    copy.src.texture = 0x400003000ull;
    copy.src.generation = 5;
    copy.flags = 0x15u;
    for (uint32_t i = 0; i < 6; i++) {
        copy.dst_region[i] = 20u + i;
        copy.src_region[i] = 30u + i;
    }
    NvnOpReportCounter report = {NVN_REPORT_TYPE_MAX, 0, 0x412bbbfe0ull};
    NvnOpBindImage images;
    memset(&images, 0, sizeof images);
    images.stage = 4;
    images.first = 7;
    images.count = 2;
    images.handle[0] = 0x100000001ull;
    images.handle[1] = 0x200000002ull;
    CHECK(nvn_oplist_append(&l, NVN_OP_CLEAR_DEPTH_STENCIL, &ds, sizeof ds, 0));
    CHECK(nvn_oplist_append(&l, NVN_OP_CLEAR_TEXTURE, &clear, sizeof clear, 0));
    CHECK(nvn_oplist_append(&l, NVN_OP_COPY_TEXTURE, &copy, sizeof copy, 0));
    CHECK(nvn_oplist_append(&l, NVN_OP_REPORT_COUNTER, &report, sizeof report, 0));
    CHECK(nvn_oplist_append(&l, NVN_OP_BIND_IMAGE, &images, sizeof images, 0));
    CHECK(l.ops == 5);

    size_t pos = 0;
    NvnOpHeader h;
    const void* p;
    CHECK(nvn_oplist_next(&l, &pos, &h, &p) && h.code == NVN_OP_CLEAR_DEPTH_STENCIL && h.bytes == sizeof ds);
    const NvnOpClearDepthStencil* got_ds = p;
    CHECK(got_ds->depth_bits == 0x3F800000u && got_ds->depth_enable == 1u);
    CHECK(got_ds->stencil == 0x2Au && got_ds->stencil_mask == 0xFFu);

    CHECK(nvn_oplist_next(&l, &pos, &h, &p) && h.code == NVN_OP_CLEAR_TEXTURE && h.bytes == sizeof clear);
    const NvnOpClearTexture* got_clear = p;
    CHECK(got_clear->target.texture == 0x400001000ull && got_clear->target.generation == 3);
    CHECK(got_clear->target.has_view == 1 && got_clear->target.view.base_level == 2);
    CHECK(got_clear->target.view.base_layer == 4 && got_clear->kind == NVN_CLEAR_KIND_INT);
    CHECK(got_clear->mask == 0xFu && got_clear->region[5] == 15u && got_clear->color[3] == 0x103u);

    CHECK(nvn_oplist_next(&l, &pos, &h, &p) && h.code == NVN_OP_COPY_TEXTURE && h.bytes == sizeof copy);
    const NvnOpCopyTexture* got_copy = p;
    CHECK(got_copy->dst.texture == 0x400002000ull && got_copy->dst.generation == 4);
    CHECK(got_copy->src.texture == 0x400003000ull && got_copy->src.generation == 5);
    CHECK(got_copy->flags == 0x15u && got_copy->dst_region[5] == 25u && got_copy->src_region[5] == 35u);

    CHECK(nvn_oplist_next(&l, &pos, &h, &p) && h.code == NVN_OP_REPORT_COUNTER && h.bytes == sizeof report);
    const NvnOpReportCounter* got_report = p;
    CHECK(got_report->type == NVN_REPORT_TYPE_MAX && got_report->address == 0x412bbbfe0ull);

    CHECK(nvn_oplist_next(&l, &pos, &h, &p) && h.code == NVN_OP_BIND_IMAGE && h.bytes == sizeof images);
    const NvnOpBindImage* got_images = p;
    CHECK(got_images->stage == 4 && got_images->first == 7 && got_images->count == 2);
    CHECK(got_images->handle[0] == 0x100000001ull && got_images->handle[1] == 0x200000002ull);
    CHECK(got_images->handle[2] == 0);
    CHECK(!nvn_oplist_next(&l, &pos, &h, &p));
    nvn_oplist_free(&l);
}

static void test_u2_event_and_sync_ops(void) {
    CHECK(NVN_OP_SIGNAL_EVENT < NVN_OP_COUNT && NVN_OP_WAIT_SYNC < NVN_OP_COUNT);
    NvnOpList l = {0};
    NvnOpSignalEvent signal = {0x400001000ull, 9u, NVN_EVENT_SIGNAL_WRITE, 0x1234u, 1u};
    NvnOpWaitEvent wait = {0x400001000ull, 9u, NVN_EVENT_WAIT_EQUAL, 0x1234u, 0u};
    NvnOpReportValue value = {0xABCDEF01u, 0u, 0x400002000ull};
    NvnOpFenceSync fence = {0x400003000ull, 4u, NVN_SYNC_CONDITION_ALL_GPU_COMMANDS_COMPLETE, 0u};
    NvnOpWaitSync wait_sync = {0x400003000ull, 4u, 0u};
    CHECK(nvn_oplist_append(&l, NVN_OP_SIGNAL_EVENT, &signal, sizeof signal, 0));
    CHECK(nvn_oplist_append(&l, NVN_OP_WAIT_EVENT, &wait, sizeof wait, 0));
    CHECK(nvn_oplist_append(&l, NVN_OP_REPORT_VALUE, &value, sizeof value, 0));
    CHECK(nvn_oplist_append(&l, NVN_OP_FENCE_SYNC, &fence, sizeof fence, 0));
    CHECK(nvn_oplist_append(&l, NVN_OP_WAIT_SYNC, &wait_sync, sizeof wait_sync, 0));
    CHECK(l.ops == 5);

    size_t pos = 0;
    NvnOpHeader h;
    const void* p;
    CHECK(nvn_oplist_next(&l, &pos, &h, &p) && h.code == NVN_OP_SIGNAL_EVENT && h.bytes == sizeof signal);
    const NvnOpSignalEvent* got_signal = p;
    CHECK(got_signal->event == 0x400001000ull && got_signal->generation == 9u && got_signal->mode == 0u);
    CHECK(got_signal->value == 0x1234u && got_signal->location == 1u);

    CHECK(nvn_oplist_next(&l, &pos, &h, &p) && h.code == NVN_OP_WAIT_EVENT && h.bytes == sizeof wait);
    const NvnOpWaitEvent* got_wait = p;
    CHECK(got_wait->event == 0x400001000ull && got_wait->generation == 9u && got_wait->mode == 0u);
    CHECK(got_wait->value == 0x1234u && got_wait->reserved == 0u);

    CHECK(nvn_oplist_next(&l, &pos, &h, &p) && h.code == NVN_OP_REPORT_VALUE && h.bytes == sizeof value);
    const NvnOpReportValue* got_value = p;
    CHECK(got_value->value == 0xABCDEF01u && got_value->address == 0x400002000ull);

    CHECK(nvn_oplist_next(&l, &pos, &h, &p) && h.code == NVN_OP_FENCE_SYNC && h.bytes == sizeof fence);
    const NvnOpFenceSync* got_fence = p;
    CHECK(got_fence->sync == 0x400003000ull && got_fence->generation == 4u && got_fence->condition == 0u);

    CHECK(nvn_oplist_next(&l, &pos, &h, &p) && h.code == NVN_OP_WAIT_SYNC && h.bytes == sizeof wait_sync);
    const NvnOpWaitSync* got_wait_sync = p;
    CHECK(got_wait_sync->sync == 0x400003000ull && got_wait_sync->generation == 4u && got_wait_sync->reserved == 0u);
    CHECK(!nvn_oplist_next(&l, &pos, &h, &p));
    nvn_oplist_free(&l);
}

static void test_growth(void) {
    NvnOpList l = {0};
    for (uint32_t i = 0; i < 5000; i++) {
        NvnOpBarrier b = {i, 0};
        CHECK(nvn_oplist_append(&l, NVN_OP_BARRIER, &b, sizeof b, 0));
    }
    size_t pos = 0;
    NvnOpHeader h;
    const void* p;
    for (uint32_t i = 0; i < 5000; i++) {
        CHECK(nvn_oplist_next(&l, &pos, &h, &p) && ((const NvnOpBarrier*)p)->bits == i);
    }
    CHECK(!nvn_oplist_next(&l, &pos, &h, &p));
    nvn_oplist_free(&l);
}

static uint64_t publish_call(NvnListStore* s, const uint64_t* targets, unsigned count) {
    NvnOpList l = {0};
    for (unsigned i = 0; i < count; i++) {
        NvnOpCall call = {targets[i]};
        CHECK(nvn_list_ref(s, targets[i]));
        CHECK(nvn_oplist_append(&l, NVN_OP_CALL, &call, sizeof call, 0));
    }
    uint64_t handle = nvn_list_publish(s, &l);
    CHECK(handle);
    return handle;
}

static void test_handles(void) {
    NvnListStore s = {0};
    NvnOpList l = {0};
    NvnOpBarrier b = {1, 0};
    CHECK(nvn_oplist_append(&l, NVN_OP_BARRIER, &b, sizeof b, 0));
    uint64_t h = nvn_list_publish(&s, &l);
    CHECK(h && !(h & 1) && (h >> 32) && !l.data); /* never 0, bit 0 clear, a generation, the list moved */
    const NvnOpList* found = nvn_list_find(&s, h);
    CHECK(found && found->ops == 1);
    CHECK(!nvn_list_find(&s, 0) && !nvn_list_find(&s, h | 1) && !nvn_list_find(&s, h & 0xFFFFFFFFull));
    CHECK(!nvn_list_find(&s, h + 2) && !nvn_list_find(&s, (h & 0xFFFFFFFFull) | (5ull << 32)));
    CHECK(!nvn_list_find(&s, 0xFFFFFFFE00000000ull | (h & 0xFFFFFFFFull)));
    CHECK(nvn_list_live(&s) == 1);

    CHECK(nvn_list_ref(&s, h));
    nvn_list_unref(&s, h);
    CHECK(nvn_list_find(&s, h)); /* one reference left */
    nvn_list_unref(&s, h);
    CHECK(!nvn_list_find(&s, h) && !nvn_list_ref(&s, h) && nvn_list_live(&s) == 0);
    nvn_list_unref(&s, h); /* a dead handle is ignored */

    /* the slot is used again with a new generation: the old handle stays dead */
    NvnOpList l2 = {0};
    CHECK(nvn_oplist_append(&l2, NVN_OP_BARRIER, &b, sizeof b, 0));
    uint64_t h2 = nvn_list_publish(&s, &l2);
    CHECK(h2 && (h2 & 0xFFFFFFFFull) == (h & 0xFFFFFFFFull) && h2 != h);
    CHECK(!nvn_list_find(&s, h) && nvn_list_find(&s, h2));
    nvn_list_store_free(&s);
}

/* the store grows while a replay holds a list pointer: the pointer must stay valid (the GPU thread reads it) */
static void test_find_pointer_stable(void) {
    NvnListStore s = {0};
    NvnOpBarrier b = {1, 0};
    NvnOpList first = {0};
    CHECK(nvn_oplist_append(&first, NVN_OP_BARRIER, &b, sizeof b, 0));
    uint64_t h = nvn_list_publish(&s, &first);
    const NvnOpList* held = nvn_list_find(&s, h);
    CHECK(held && held->ops == 1);
    for (uint32_t i = 0; i < 300; i++) { /* several growths of the slot array */
        NvnOpList l = {0};
        CHECK(nvn_oplist_append(&l, NVN_OP_BARRIER, &b, sizeof b, 0));
        CHECK(nvn_list_publish(&s, &l));
    }
    CHECK(nvn_list_find(&s, h) == held && held->ops == 1);
    nvn_list_store_free(&s);
}

static void test_call_release(void) {
    NvnListStore s = {0};
    NvnOpList la = {0};
    NvnOpBarrier b = {7, 0};
    CHECK(nvn_oplist_append(&la, NVN_OP_BARRIER, &b, sizeof b, 0));
    uint64_t a = nvn_list_publish(&s, &la);
    uint64_t twice[2] = {a, a};
    uint64_t c = publish_call(&s, twice, 2); /* c names a two times */
    CHECK(nvn_list_live(&s) == 2);
    nvn_list_unref(&s, a); /* the owner's reference goes: c still holds two */
    CHECK(nvn_list_find(&s, a) && nvn_list_live(&s) == 2);
    nvn_list_unref(&s, c); /* c goes and gives both references of a back */
    CHECK(!nvn_list_find(&s, a) && !nvn_list_find(&s, c) && nvn_list_live(&s) == 0 && !s.leaked);
    nvn_list_store_free(&s);
}

static void test_deep_chain(void) {
    enum { DEPTH = 20000 };
    NvnListStore s = {0};
    NvnOpList l0 = {0};
    CHECK(nvn_oplist_append(&l0, NVN_OP_BARRIER, NULL, 0, 0));
    uint64_t top = nvn_list_publish(&s, &l0);
    for (int i = 0; i < DEPTH; i++) {
        uint64_t next = publish_call(&s, &top, 1);
        nvn_list_unref(&s, top); /* the new list holds the old one now */
        top = next;
    }
    CHECK(nvn_list_live(&s) == DEPTH + 1);
    nvn_list_unref(&s, top); /* the whole chain goes without a recursion */
    CHECK(nvn_list_live(&s) == 0 && !s.leaked);
    nvn_list_store_free(&s);
}

static void test_many_lists(void) {
    enum { N = 1000 };
    NvnListStore s = {0};
    static uint64_t handles[N];
    for (int i = 0; i < N; i++) {
        NvnOpList l = {0};
        NvnOpBarrier b = {(uint32_t)i, 0};
        CHECK(nvn_oplist_append(&l, NVN_OP_BARRIER, &b, sizeof b, 0));
        handles[i] = nvn_list_publish(&s, &l);
        CHECK(handles[i]);
    }
    for (int i = 0; i < N; i++) {
        const NvnOpList* l = nvn_list_find(&s, handles[i]);
        size_t pos = 0;
        NvnOpHeader h;
        const void* p;
        CHECK(l && nvn_oplist_next(l, &pos, &h, &p) && ((const NvnOpBarrier*)p)->bits == (uint32_t)i);
    }
    for (int i = 0; i < N; i += 2) nvn_list_unref(&s, handles[i]);
    CHECK(nvn_list_live(&s) == N / 2);
    nvn_list_store_free(&s);
}

static void test_oplist_copy(void) {
    NvnListStore s = {0};
    NvnOpList inner = {0}, src = {0}, dst = {0};
    NvnOpBarrier barrier = {7u, 0};
    struct {
        NvnOpBarrier raw;
        uint32_t native[2];
    } marked = {{9u, 0u}, {0xAAu, 0xBBu}};
    NvnOpClearColor color = {1u, 3u, {1u, 2u, 3u, 4u}};
    CHECK(nvn_oplist_append(&inner, NVN_OP_BARRIER, &barrier, sizeof barrier, 0));
    uint64_t inner_handle = nvn_list_publish(&s, &inner);
    CHECK(inner_handle && nvn_list_live(&s) == 1);
    CHECK(nvn_oplist_append(&src, NVN_OP_CLEAR_COLOR, &color, sizeof color, 0));
    CHECK(nvn_oplist_append(&src, NVN_OP_BARRIER, &marked, sizeof marked.raw, sizeof marked.native));
    CHECK(nvn_list_ref(&s, inner_handle)); /* as CallCommands does for the CALL it records */
    NvnOpCall call = {inner_handle};
    CHECK(nvn_oplist_append(&src, NVN_OP_CALL, &call, sizeof call, 0));
    CHECK(nvn_oplist_append(&src, NVN_OP_BARRIER, &barrier, sizeof barrier, 0));
    uint64_t src_handle = nvn_list_publish(&s, &src);
    CHECK(src_handle);

    uint64_t failed = 1;
    CHECK(nvn_oplist_copy(&dst, nvn_list_find(&s, src_handle), &s, &failed) && !failed);
    size_t pa = 0, pb = 0;
    NvnOpHeader ha, hb;
    const void* x;
    const void* y;
    uint32_t ops = 0;
    for (;;) {
        int a = nvn_oplist_next(nvn_list_find(&s, src_handle), &pa, &ha, &x);
        int b = nvn_oplist_next(&dst, &pb, &hb, &y);
        CHECK(a == b);
        if (!a) break;
        CHECK(ha.code == hb.code && ha.bytes == hb.bytes && ha.raw_bytes == hb.raw_bytes &&
              ha.native_bytes == hb.native_bytes && !memcmp(x, y, ha.bytes));
        ops++;
    }
    CHECK(ops == 4);

    /* The copied CALL holds its own reference, so the source can go. */
    nvn_list_unref(&s, src_handle);
    CHECK(nvn_list_find(&s, inner_handle) != NULL && nvn_list_live(&s) == 1);
    uint64_t dst_handle = nvn_list_publish(&s, &dst);
    nvn_list_unref(&s, inner_handle); /* the owner's reference of the inner list */
    CHECK(nvn_list_find(&s, inner_handle) != NULL);
    nvn_list_unref(&s, dst_handle);
    CHECK(!nvn_list_find(&s, inner_handle) && nvn_list_live(&s) == 0 && !s.leaked);
    nvn_list_store_free(&s);
}

static void test_owner_claim(void) {
    uint32_t owner = 0;
    const uint32_t a = 11, b = 22;
    CHECK(!nvn_owner_claim(&owner, 0) && owner == 0);      /* self 0 is refused, also when free */
    CHECK(nvn_owner_claim(&owner, a) == 1 && owner == a);  /* A claims */
    CHECK(!nvn_owner_claim(&owner, b) && owner == a);      /* B does not take it from A */
    CHECK(!nvn_owner_claim(&owner, a) && owner == a);      /* the owner never nests */
    nvn_owner_release(&owner);
    CHECK(owner == 0);
    CHECK(nvn_owner_claim(&owner, b) == 1 && owner == b);  /* B claims after the release */
    nvn_owner_release(&owner);
    CHECK(owner == 0);
}

static void test_op_code_names(void) {
    CHECK(sizeof nvn_op_code_names / sizeof nvn_op_code_names[0] == NVN_OP_COUNT);
    for (uint32_t i = 0; i < NVN_OP_COUNT; i++) {
        const char* name = nvn_op_code_names[i];
        CHECK(name != NULL);
        CHECK(name && name[0] != '\0');
    }
    CHECK(!strcmp(nvn_op_code_name(NVN_OP_NONE), "NONE"));
    CHECK(!strcmp(nvn_op_code_name(NVN_OP_DRAW), "DRAW"));
    CHECK(!strcmp(nvn_op_code_name(NVN_OP_SET_RENDER_TARGETS), "SET_RENDER_TARGETS"));
    CHECK(!strcmp(nvn_op_code_name(NVN_OP_BIND_PROGRAM), "BIND_PROGRAM"));
    CHECK(!strcmp(nvn_op_code_name(NVN_OP_COUNT), "?"));
    CHECK(!strcmp(nvn_op_code_name((NvnOpCode)-1), "?"));
}

static int append_with_native(NvnOpList* l, NvnOpCode code, const void* raw, uint32_t raw_bytes,
                              const void* native, uint32_t native_bytes) {
    uint8_t payload[NVN_OP_MAX_PAYLOAD];
    if (!l || !raw || !raw_bytes || raw_bytes > sizeof payload || native_bytes > sizeof payload - raw_bytes) return 0;
    if (native_bytes && !native) return 0;
    memcpy(payload, raw, raw_bytes);
    if (native_bytes) memcpy(payload + raw_bytes, native, native_bytes);
    return nvn_oplist_append(l, code, payload, raw_bytes, native_bytes);
}

static void test_native_bind_state(void) {
    NvnOpList l = {0};
    NvnOpBindState color_raw = {NVN_STATE_COLOR, 1, {0x08370000u, 0, 0, 0, 0}};
    NvnNativeBindStateColor color;
    memset(&color, 0, sizeof color);
    color.header.native_version = NVN_NATIVE_VERSION;
    color.header.native_bytes = (uint32_t)sizeof color;
    color.kind = NVN_STATE_COLOR;
    color.logic_op = 0x35u;
    color.alpha_test = 0x9u;
    color.blend_enable[0] = 1u;
    color.blend_enable[1] = 0u;
    color.blend_enable[2] = 1u;
    color.blend_enable[3] = 1u;
    color.blend_enable[4] = 0u;
    color.blend_enable[5] = 0u;
    color.blend_enable[6] = 1u;
    color.blend_enable[7] = 0u;
    NvnOpBindState ms_raw = {NVN_STATE_MULTISAMPLE, 5,
                             {5u, 0x11111111u, 0x22222222u, 0x33333333u, 0x44444444u}};
    NvnNativeBindStateMultisample ms;
    memset(&ms, 0, sizeof ms);
    ms.header.native_version = NVN_NATIVE_VERSION;
    ms.header.native_bytes = (uint32_t)sizeof ms;
    ms.kind = NVN_STATE_MULTISAMPLE;
    ms.enable = 1u;
    ms.dither = 1u;
    ms.sample_locations[0] = 0x11111111u;
    ms.sample_locations[1] = 0x22222222u;
    ms.sample_locations[2] = 0x33333333u;
    ms.sample_locations[3] = 0x44444444u;
    NvnOpBindState enable_raw = {NVN_STATE_RENDER_ENABLE, 4,
                                 {NVN_RENDER_ENABLE_FORM_CONDITIONAL, 1u, 0x01020304u, 0x05060708u}};
    NvnNativeBindStateRenderEnable enable;
    memset(&enable, 0, sizeof enable);
    enable.header.native_version = NVN_NATIVE_VERSION;
    enable.header.native_bytes = (uint32_t)sizeof enable;
    enable.kind = NVN_STATE_RENDER_ENABLE;
    enable.form = NVN_RENDER_ENABLE_FORM_CONDITIONAL;
    enable.condition = 1u;
    enable.sync = 0x0102030405060708ull;
    CHECK(append_with_native(&l, NVN_OP_BIND_STATE, &color_raw, sizeof color_raw, &color, sizeof color));
    CHECK(append_with_native(&l, NVN_OP_BIND_STATE, &ms_raw, sizeof ms_raw, &ms, sizeof ms));
    CHECK(append_with_native(&l, NVN_OP_BIND_STATE, &enable_raw, sizeof enable_raw, &enable, sizeof enable));
    CHECK(l.ops == 3);
    size_t pos = 0;
    NvnOpHeader h;
    const void* p;
    CHECK(nvn_oplist_next(&l, &pos, &h, &p) && h.code == NVN_OP_BIND_STATE);
    CHECK(h.raw_bytes == sizeof color_raw && h.native_bytes == sizeof color && !memcmp(p, &color_raw, sizeof color_raw));
    NvnNativeBindStateColor got_color;
    memcpy(&got_color, (const uint8_t*)p + h.raw_bytes, sizeof got_color);
    CHECK(got_color.header.native_version == 1u && got_color.header.native_bytes == sizeof color);
    CHECK(got_color.kind == NVN_STATE_COLOR && got_color.logic_op == 0x35u && got_color.alpha_test == 0x9u);
    CHECK(got_color.blend_enable[0] == 1u && got_color.blend_enable[1] == 0u && got_color.blend_enable[6] == 1u);
    CHECK(nvn_oplist_next(&l, &pos, &h, &p) && h.code == NVN_OP_BIND_STATE);
    CHECK(h.raw_bytes == sizeof ms_raw && h.native_bytes == sizeof ms && !memcmp(p, &ms_raw, sizeof ms_raw));
    NvnNativeBindStateMultisample got_ms;
    memcpy(&got_ms, (const uint8_t*)p + h.raw_bytes, sizeof got_ms);
    CHECK(got_ms.header.native_version == 1u && got_ms.header.native_bytes == 72u);
    CHECK(got_ms.kind == NVN_STATE_MULTISAMPLE && got_ms.enable == 1u && got_ms.dither == 1u);
    CHECK(got_ms.sample_locations[0] == 0x11111111u && got_ms.sample_locations[3] == 0x44444444u);
    CHECK(nvn_oplist_next(&l, &pos, &h, &p) && h.code == NVN_OP_BIND_STATE);
    CHECK(h.raw_bytes == sizeof enable_raw && h.native_bytes == sizeof enable &&
          !memcmp(p, &enable_raw, sizeof enable_raw));
    NvnNativeBindStateRenderEnable got_enable;
    memcpy(&got_enable, (const uint8_t*)p + h.raw_bytes, sizeof got_enable);
    CHECK(got_enable.header.native_version == 1u && got_enable.header.native_bytes == 32u);
    CHECK(got_enable.kind == NVN_STATE_RENDER_ENABLE && got_enable.form == 1u && got_enable.condition == 1u);
    CHECK(got_enable.sync == 0x0102030405060708ull);
    CHECK(!nvn_oplist_next(&l, &pos, &h, &p));
    nvn_oplist_free(&l);
}

static void test_native_bind_program(void) {
    NvnOpList l = {0};
    NvnOpBindProgram compute_raw;
    memset(&compute_raw, 0, sizeof compute_raw);
    compute_raw.program = 0x400002000ull;
    compute_raw.set_ns = 0x123456789abcdef0ull;
    compute_raw.stage_mask = 0x20u;
    compute_raw.program_mask = 0x20u;
    compute_raw.word_count = NVN_PROGRAM_COMPUTE_WORDS;
    for (uint32_t i = 0; i < NVN_PROGRAM_COMPUTE_WORDS; i++) compute_raw.words[i] = 0x100u + i;
    NvnNativeBindProgram compute;
    memset(&compute, 0, sizeof compute);
    compute.header.native_version = NVN_NATIVE_VERSION;
    compute.header.native_bytes = NVN_NATIVE_PROGRAM_HEADER_BYTES + NVN_NATIVE_PROGRAM_STAGE_BYTES;
    compute.program = compute_raw.program;
    compute.generation = 0xABCDEF01u;
    compute.stage_mask = compute_raw.stage_mask;
    compute.set_ns = compute_raw.set_ns;
    compute.program_mask = compute_raw.program_mask;
    compute.stage_count = 1u;
    compute.stages[0].stage = NVN_PROGRAM_STAGE_COMPUTE;
    compute.stages[0].kind = NVN_NATIVE_PROGRAM_STAGE_KIND_COMPUTE;
    uint32_t* compute_fields = &compute.stages[0].fields.compute.code_offset;
    for (uint32_t i = 0; i < 17u; i++) compute_fields[i] = 0x200u + i;
    NvnOpBindProgram graphics_raw;
    memset(&graphics_raw, 0, sizeof graphics_raw);
    graphics_raw.program = 0x400003000ull;
    graphics_raw.set_ns = 0x55u;
    graphics_raw.stage_mask = 0x3u;
    graphics_raw.program_mask = 0x3u;
    graphics_raw.word_count = 30u;
    NvnNativeBindProgram graphics;
    memset(&graphics, 0, sizeof graphics);
    graphics.header.native_version = NVN_NATIVE_VERSION;
    graphics.header.native_bytes = NVN_NATIVE_PROGRAM_HEADER_BYTES;
    graphics.program = graphics_raw.program;
    graphics.generation = 7u;
    graphics.stage_mask = graphics_raw.stage_mask;
    graphics.set_ns = graphics_raw.set_ns;
    graphics.program_mask = graphics_raw.program_mask;
    graphics.stage_count = 0u;
    CHECK(append_with_native(&l, NVN_OP_BIND_PROGRAM, &compute_raw, sizeof compute_raw, &compute,
                             compute.header.native_bytes));
    CHECK(append_with_native(&l, NVN_OP_BIND_PROGRAM, &graphics_raw, sizeof graphics_raw, &graphics,
                             graphics.header.native_bytes));
    CHECK(l.ops == 2);
    size_t pos = 0;
    NvnOpHeader h;
    const void* p;
    CHECK(nvn_oplist_next(&l, &pos, &h, &p) && h.code == NVN_OP_BIND_PROGRAM);
    CHECK(h.raw_bytes == sizeof compute_raw && h.native_bytes == 152u &&
          !memcmp(p, &compute_raw, sizeof compute_raw));
    NvnNativeBindProgram got_compute;
    memcpy(&got_compute, (const uint8_t*)p + h.raw_bytes, h.native_bytes);
    CHECK(got_compute.header.native_version == 1u && got_compute.header.native_bytes == 152u);
    CHECK(got_compute.program == compute_raw.program && got_compute.generation == 0xABCDEF01u);
    CHECK(got_compute.stage_mask == 0x20u && got_compute.set_ns == compute_raw.set_ns);
    CHECK(got_compute.program_mask == 0x20u && got_compute.stage_count == 1u);
    CHECK(got_compute.stages[0].stage == NVN_PROGRAM_STAGE_COMPUTE &&
          got_compute.stages[0].kind == NVN_NATIVE_PROGRAM_STAGE_KIND_COMPUTE);
    const uint32_t* got_fields = &got_compute.stages[0].fields.compute.code_offset;
    for (uint32_t i = 0; i < 17u; i++) CHECK(got_fields[i] == 0x200u + i);
    CHECK(nvn_oplist_next(&l, &pos, &h, &p) && h.code == NVN_OP_BIND_PROGRAM);
    CHECK(h.raw_bytes == sizeof graphics_raw && h.native_bytes == 40u &&
          !memcmp(p, &graphics_raw, sizeof graphics_raw));
    NvnNativeBindProgram got_graphics;
    memset(&got_graphics, 0, sizeof got_graphics);
    memcpy(&got_graphics, (const uint8_t*)p + h.raw_bytes, h.native_bytes);
    CHECK(got_graphics.header.native_version == 1u && got_graphics.header.native_bytes == 40u);
    CHECK(got_graphics.program == graphics_raw.program && got_graphics.generation == 7u);
    CHECK(got_graphics.stage_mask == 0x3u && got_graphics.program_mask == 0x3u &&
          got_graphics.stage_count == 0u);
    CHECK(!nvn_oplist_next(&l, &pos, &h, &p));
    nvn_oplist_free(&l);
}

static void test_native_bind_vertex_attrib(void) {
    NvnOpList l = {0};
    NvnOpBindVertexAttrib raw;
    memset(&raw, 0, sizeof raw);
    raw.count = 2u;
    raw.w[0] = 0x2468ACE5u; /* enabled=1, format=291, offset=4441, stream=5 */
    raw.w[1] = 0x12345645u; /* enabled=1, format=145, offset=10412, stream=5 */
    NvnNativeBindVertexAttrib native;
    memset(&native, 0, sizeof native);
    native.header.native_version = NVN_NATIVE_VERSION;
    native.header.native_bytes = NVN_NATIVE_HEADER_BYTES + 2u * NVN_NATIVE_VERTEX_ATTRIB_BYTES;
    native.attribs[0] = (NvnNativeVertexAttrib){1u, 291u, 4441u, 5u};
    native.attribs[1] = (NvnNativeVertexAttrib){1u, 145u, 10412u, 5u};
    CHECK(append_with_native(&l, NVN_OP_BIND_VERTEX_ATTRIB, &raw, sizeof raw, &native,
                             native.header.native_bytes));
    CHECK(l.ops == 1);
    size_t pos = 0;
    NvnOpHeader h;
    const void* p;
    CHECK(nvn_oplist_next(&l, &pos, &h, &p) && h.code == NVN_OP_BIND_VERTEX_ATTRIB);
    CHECK(h.raw_bytes == sizeof raw && h.native_bytes == 40u && !memcmp(p, &raw, sizeof raw));
    NvnNativeBindVertexAttrib got;
    memset(&got, 0, sizeof got);
    memcpy(&got, (const uint8_t*)p + h.raw_bytes, h.native_bytes);
    CHECK(got.header.native_version == 1u && got.header.native_bytes == 40u);
    CHECK(got.attribs[0].enabled == 1u && got.attribs[0].format_index == 291u);
    CHECK(got.attribs[0].relative_offset == 4441u && got.attribs[0].stream_index == 5u);
    CHECK(got.attribs[1].enabled == 1u && got.attribs[1].format_index == 145u);
    CHECK(got.attribs[1].relative_offset == 10412u && got.attribs[1].stream_index == 5u);
    CHECK(!nvn_oplist_next(&l, &pos, &h, &p));
    nvn_oplist_free(&l);
}

static void test_native_set_raster(void) {
    NvnOpList l = {0};
    NvnOpRaster line_raw = {NVN_RASTER_LINE_WIDTH, {0x40200000u, 0, 0}}; /* 2.5f */
    NvnNativeRasterLineWidth line;
    memset(&line, 0, sizeof line);
    line.header.native_version = NVN_NATIVE_VERSION;
    line.header.native_bytes = (uint32_t)sizeof line;
    line.which = NVN_RASTER_LINE_WIDTH;
    line.line_width = 2.5f;
    NvnOpRaster bounds_raw = {NVN_RASTER_DEPTH_BOUNDS, {1u, 0x3E800000u, 0x3F400000u}}; /* 0.25f, 0.75f */
    NvnNativeRasterDepthBounds bounds;
    memset(&bounds, 0, sizeof bounds);
    bounds.header.native_version = NVN_NATIVE_VERSION;
    bounds.header.native_bytes = (uint32_t)sizeof bounds;
    bounds.which = NVN_RASTER_DEPTH_BOUNDS;
    bounds.depth_bounds_enabled = 1u;
    bounds.min_depth = 0.25f;
    bounds.max_depth = 0.75f;
    CHECK(append_with_native(&l, NVN_OP_SET_RASTER, &line_raw, sizeof line_raw, &line, sizeof line));
    CHECK(append_with_native(&l, NVN_OP_SET_RASTER, &bounds_raw, sizeof bounds_raw, &bounds, sizeof bounds));
    CHECK(l.ops == 2);
    size_t pos = 0;
    NvnOpHeader h;
    const void* p;
    CHECK(nvn_oplist_next(&l, &pos, &h, &p) && h.code == NVN_OP_SET_RASTER);
    CHECK(h.raw_bytes == sizeof line_raw && h.native_bytes == sizeof line && !memcmp(p, &line_raw, sizeof line_raw));
    NvnNativeRasterLineWidth got_line;
    memcpy(&got_line, (const uint8_t*)p + h.raw_bytes, sizeof got_line);
    CHECK(got_line.header.native_version == 1u && got_line.header.native_bytes == 16u);
    CHECK(got_line.which == NVN_RASTER_LINE_WIDTH && got_line.line_width == 2.5f);
    CHECK(nvn_oplist_next(&l, &pos, &h, &p) && h.code == NVN_OP_SET_RASTER);
    CHECK(h.raw_bytes == sizeof bounds_raw && h.native_bytes == sizeof bounds &&
          !memcmp(p, &bounds_raw, sizeof bounds_raw));
    NvnNativeRasterDepthBounds got_bounds;
    memcpy(&got_bounds, (const uint8_t*)p + h.raw_bytes, sizeof got_bounds);
    CHECK(got_bounds.header.native_version == 1u && got_bounds.header.native_bytes == 24u);
    CHECK(got_bounds.which == NVN_RASTER_DEPTH_BOUNDS && got_bounds.depth_bounds_enabled == 1u);
    CHECK(got_bounds.min_depth == 0.25f && got_bounds.max_depth == 0.75f);
    CHECK(!nvn_oplist_next(&l, &pos, &h, &p));
    nvn_oplist_free(&l);
}

static void test_native_counters(void) {
    NvnOpList l = {0};
    NvnOpReportCounter report_raw = {NVN_NATIVE_REPORT_TYPE_MULTI, 0, 0x412bbbfe0ull};
    NvnNativeReportCounter report;
    memset(&report, 0, sizeof report);
    report.header.native_version = NVN_NATIVE_VERSION;
    report.header.native_bytes = (uint32_t)sizeof report;
    report.counter_type = NVN_NATIVE_REPORT_TYPE_MULTI;
    report.address = report_raw.address;
    report.query_kind = NVN_REPORT_QUERY_MULTI;
    report.report_count = NVN_NATIVE_REPORT_COUNT_MULTI;
    report.stride = NVN_NATIVE_REPORT_STRIDE_BYTES;
    NvnOpResetCounter reset_raw = {3u, 0};
    NvnNativeResetCounter reset;
    memset(&reset, 0, sizeof reset);
    reset.header.native_version = NVN_NATIVE_VERSION;
    reset.header.native_bytes = (uint32_t)sizeof reset;
    reset.counter_type = 3u;
    reset.reset_word_table_index = 3u;
    CHECK(append_with_native(&l, NVN_OP_REPORT_COUNTER, &report_raw, sizeof report_raw, &report, sizeof report));
    CHECK(append_with_native(&l, NVN_OP_RESET_COUNTER, &reset_raw, sizeof reset_raw, &reset, sizeof reset));
    CHECK(l.ops == 2);
    size_t pos = 0;
    NvnOpHeader h;
    const void* p;
    CHECK(nvn_oplist_next(&l, &pos, &h, &p) && h.code == NVN_OP_REPORT_COUNTER);
    CHECK(h.raw_bytes == sizeof report_raw && h.native_bytes == sizeof report &&
          !memcmp(p, &report_raw, sizeof report_raw));
    NvnNativeReportCounter got_report;
    memcpy(&got_report, (const uint8_t*)p + h.raw_bytes, sizeof got_report);
    CHECK(got_report.header.native_version == 1u && got_report.header.native_bytes == 40u);
    CHECK(got_report.counter_type == 15u && got_report.address == 0x412bbbfe0ull);
    CHECK(got_report.query_kind == NVN_REPORT_QUERY_MULTI && got_report.report_count == 4u &&
          got_report.stride == 4u);
    CHECK(nvn_oplist_next(&l, &pos, &h, &p) && h.code == NVN_OP_RESET_COUNTER);
    CHECK(h.raw_bytes == sizeof reset_raw && h.native_bytes == sizeof reset &&
          !memcmp(p, &reset_raw, sizeof reset_raw));
    NvnNativeResetCounter got_reset;
    memcpy(&got_reset, (const uint8_t*)p + h.raw_bytes, sizeof got_reset);
    CHECK(got_reset.header.native_version == 1u && got_reset.header.native_bytes == 16u);
    CHECK(got_reset.counter_type == 3u && got_reset.reset_word_table_index == 3u);
    CHECK(!nvn_oplist_next(&l, &pos, &h, &p));
    nvn_oplist_free(&l);
}

static void test_native_object_refs(void) {
    NvnOpList l = {0};
    NvnOpBindTexture texture_raw = {2u, 7u, 0x100000004ull, 0u};
    NvnNativeBindTexture texture;
    memset(&texture, 0, sizeof texture);
    texture.header.native_version = NVN_NATIVE_VERSION;
    texture.header.native_bytes = (uint32_t)sizeof texture;
    texture.texture = 0x400001000ull;
    texture.generation = 0x2Au;
    texture.resolved = 1u;
    NvnOpBindBuffer buffer_raw = {NVN_BIND_UNIFORM, 1u, 3u, 0u, 0x400000000ull, 0x1000ull};
    NvnNativeBindBuffer buffer;
    memset(&buffer, 0, sizeof buffer);
    buffer.header.native_version = NVN_NATIVE_VERSION;
    buffer.header.native_bytes = (uint32_t)sizeof buffer;
    buffer.buffer = 0x400002000ull;
    buffer.generation = 0x33u;
    buffer.resolved = 1u;
    CHECK(append_with_native(&l, NVN_OP_BIND_TEXTURE, &texture_raw, sizeof texture_raw, &texture, sizeof texture));
    CHECK(append_with_native(&l, NVN_OP_BIND_BUFFER, &buffer_raw, sizeof buffer_raw, &buffer, sizeof buffer));
    CHECK(l.ops == 2);
    size_t pos = 0;
    NvnOpHeader h;
    const void* p;
    CHECK(nvn_oplist_next(&l, &pos, &h, &p) && h.code == NVN_OP_BIND_TEXTURE);
    CHECK(h.raw_bytes == sizeof texture_raw && h.native_bytes == sizeof texture &&
          !memcmp(p, &texture_raw, sizeof texture_raw));
    NvnNativeBindTexture got_texture;
    memcpy(&got_texture, (const uint8_t*)p + h.raw_bytes, sizeof got_texture);
    CHECK(got_texture.header.native_version == 1u && got_texture.header.native_bytes == 24u);
    CHECK(got_texture.texture == 0x400001000ull && got_texture.generation == 0x2Au && got_texture.resolved == 1u);
    CHECK(nvn_oplist_next(&l, &pos, &h, &p) && h.code == NVN_OP_BIND_BUFFER);
    CHECK(h.raw_bytes == sizeof buffer_raw && h.native_bytes == sizeof buffer &&
          !memcmp(p, &buffer_raw, sizeof buffer_raw));
    NvnNativeBindBuffer got_buffer;
    memcpy(&got_buffer, (const uint8_t*)p + h.raw_bytes, sizeof got_buffer);
    CHECK(got_buffer.header.native_version == 1u && got_buffer.header.native_bytes == 24u);
    CHECK(got_buffer.buffer == 0x400002000ull && got_buffer.generation == 0x33u && got_buffer.resolved == 1u);
    CHECK(!nvn_oplist_next(&l, &pos, &h, &p));
    nvn_oplist_free(&l);
}

int main(void) {
    test_append_next();
    test_append_refused();
    test_native_block();
    test_header_alignment();
    test_bind_texture();
    test_bind_buffer();
    test_bind_state();
    test_draw_path_ops();
    test_vertex_state_and_depth_ops();
    test_gpu_ops();
    test_u2_event_and_sync_ops();
    test_growth();
    test_handles();
    test_find_pointer_stable();
    test_call_release();
    test_oplist_copy();
    test_deep_chain();
    test_many_lists();
    test_owner_claim();
    test_op_code_names();
    test_native_bind_state();
    test_native_bind_program();
    test_native_bind_vertex_attrib();
    test_native_set_raster();
    test_native_counters();
    test_native_object_refs();
    if (failures) {
        printf("%d failures\n", failures);
        return 1;
    }
    printf("nvn_cmdlist: ok\n");
    return 0;
}
