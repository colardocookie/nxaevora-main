/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* The Asagiri target wrappers, present handoff and fallback (gpu/nvn/nvn_asagiri.c): target acquire/release, the
   submission's present target, the pending-present queue and the frame_done wakeup, with mocks for Asagiri and
   Vulkan. */
#include "nx/gpu/nvn/nvn_asagiri.h"
#include <stddef.h>
#include <stdio.h>

#if defined(SNX_HAVE_ASAGIRI) && SNX_HAVE_ASAGIRI
#include <asagiri/asagiri.h>
#include <string.h>

static int failures;
#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                                     \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

/* ------------------------------------------------------------ Asagiri instance mocks */
static int mock_create_calls, mock_submit_calls;
static asagiri_result mock_create_result, mock_submit_result;
static asagiri_create_info mock_info;
static asagiri* mock_created;
static int mock_instance_marker;
static asagiri_submission mock_submission;
#define MOCK_STREAM_MAX 256u
static uint8_t mock_stream[MOCK_STREAM_MAX];
static uint32_t mock_stream_length;

asagiri_result asagiri_create(const asagiri_create_info* info, asagiri** out_instance) {
    mock_create_calls++;
    if (info) mock_info = *info;
    if (mock_create_result != ASAGIRI_RESULT_OK) return mock_create_result;
    if (!out_instance) return ASAGIRI_RESULT_INVALID_ARGUMENT;
    mock_created = (asagiri*)&mock_instance_marker;
    *out_instance = mock_created;
    return ASAGIRI_RESULT_OK;
}

asagiri_result asagiri_destroy(asagiri* instance) {
    (void)instance;
    return ASAGIRI_RESULT_OK;
}

asagiri_result asagiri_submission_submit(asagiri* instance, const asagiri_submission* submission,
                                         const char** out_reason) {
    (void)instance;
    mock_submit_calls++;
    if (submission) mock_submission = *submission;
    mock_stream_length = 0;
    if (submission && submission->command_lists && submission->command_list_count > 0) {
        const asagiri_command_list* list = &submission->command_lists[0];
        const size_t length = list->length < sizeof mock_stream ? (size_t)list->length : sizeof mock_stream;
        if (list->data && length) memcpy(mock_stream, list->data, length);
        mock_stream_length = (uint32_t)length;
    }
    if (out_reason && mock_submit_result == ASAGIRI_RESULT_UNSUPPORTED) *out_reason = "unsupported";
    return mock_submit_result;
}

#define ASAGIRI_TARGETS_TEST
#include "nvn_asagiri_test_mocks.h"

static VkPhysicalDeviceMemoryProperties mock_memory_properties;

void vmaGetMemoryProperties(VmaAllocator allocator, const VkPhysicalDeviceMemoryProperties** out_properties) {
    (void)allocator;
    if (!out_properties) return;
    memset(&mock_memory_properties, 0, sizeof mock_memory_properties);
    mock_memory_properties.memoryTypeCount = 1u;
    mock_memory_properties.memoryTypes[0].propertyFlags =
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    *out_properties = &mock_memory_properties;
}

static int mock_vk_finish_calls, mock_vk_finish_lock_depth;
void vk_finish(void) {
    mock_vk_finish_calls++;
    mock_vk_finish_lock_depth = mock_vk_lock_depth;
}

#include "nx/gpu/nvn/nvn_asagiri.c"

/* The real synthetic-op emitters of nvn_cmdlist.c; the list store stays mocked above. */
#define nvn_asagiri_serialize_list test_cmdlist_serialize_list_unused
#define nvn_asagiri_buffer_free test_cmdlist_buffer_free_unused
#define nvn_list_find test_cmdlist_list_find_unused
#define g_nvn_asagiri_native test_cmdlist_asagiri_native_unused
extern int g_nvn_asagiri_native;
const NvnOpList* nvn_list_find(const NvnListStore* store, uint64_t handle);
int nvn_asagiri_serialize_list(NvnAsagiriBuffer* out, const NvnOpList* list, const NvnNativeSide* side,
                               const NvnAsagiriSerializer* ser);
void nvn_asagiri_buffer_free(NvnAsagiriBuffer* buffer);
#include "nx/gpu/nvn/nvn_side.c"
#include "nx/gpu/nvn/nvn_cmdlist.c"
#undef g_nvn_asagiri_native
#undef nvn_list_find
#undef nvn_asagiri_buffer_free
#undef nvn_asagiri_serialize_list

/* ------------------------------------------------------------ test state and helpers */
static int target_seen_pm_depth[2], target_seen_vk_depth[2];

static void target_lock_hook(int release) {
    target_seen_pm_depth[release] = mock_pm_lock_depth;
    target_seen_vk_depth[release] = mock_vk_lock_depth;
}

static void reset_test_state(void) {
    mock_target_acquire_calls = 0;
    mock_target_release_calls = 0;
    mock_target_acquire_result = ASAGIRI_RESULT_OK;
    mock_target_release_result = ASAGIRI_RESULT_OK;
    memset(&mock_target_acquire_request, 0, sizeof mock_target_acquire_request);
    memset(&mock_target_release_request, 0, sizeof mock_target_release_request);
    mock_target_hook = target_lock_hook;
    target_seen_pm_depth[0] = target_seen_pm_depth[1] = -1;
    target_seen_vk_depth[0] = target_seen_vk_depth[1] = -1;
    mock_pc_init_calls = 0;
    mock_pc_signal_calls = 0;
    mock_pc_broadcast_calls = 0;
    mock_pc_wait_calls = 0;
    mock_pc_last_cond = NULL;
    mock_pc_wait_hook = NULL;
    mock_vk_present_external_calls = 0;
    mock_vk_present_external_result = 1;
    mock_vk_present_external_image = VK_NULL_HANDLE;
    mock_vk_present_external_semaphore = VK_NULL_HANDLE;
    mock_vk_present_external_layout = 0;
    mock_vk_present_external_width = mock_vk_present_external_height = 0;
    mock_vk_present_external_transform = 0;
    mock_vk_present_external_game = 0;
    mock_vk_finish_calls = 0;
    mock_vk_finish_lock_depth = -1;
    mock_submit_calls = 0;
    mock_submit_result = ASAGIRI_RESULT_OK;
    memset(&mock_submission, 0, sizeof mock_submission);
    mock_stream_length = 0;
    memset(mock_stream, 0, sizeof mock_stream);
    mock_log_calls = 0;
}

static void set_vulkan_handles(void) {
    memset(&g_vk, 0, sizeof g_vk);
    g_vk.dev = (VkDevice)(uintptr_t)0x5a;
    g_vk.gfx = (VkQueue)(uintptr_t)0x6b;
    g_vk.gfx_family = 7u;
}

static void start_asagiri(void) {
    g_nvn_asagiri_native = 1;
    mock_create_calls = 0;
    mock_create_result = ASAGIRI_RESULT_OK;
    mock_created = NULL;
    memset(&mock_info, 0, sizeof mock_info);
    CHECK(nvn_asagiri_start() == 1);
    CHECK(mock_create_calls == 1);
    CHECK(nvn_asagiri_active() == 1);
    CHECK(mock_created != NULL);
    CHECK(mock_info.callbacks.submission_done == asagiri_cb_submission_done);
    CHECK(mock_info.callbacks.frame_done == asagiri_cb_frame_done);
}

#define TEST_PRESENT_TEXTURE 0x1000ull
#define TEST_PRESENT_GENERATION 7u
static int submit_one_frame(int is_frame_last) {
    const uint64_t handles[1] = {0x1234ull};
    return nvn_asagiri_submit_frame(handles, 1, is_frame_last, TEST_PRESENT_TEXTURE, TEST_PRESENT_GENERATION);
}

static uint32_t read_le32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint64_t read_le64(const uint8_t* p) {
    return (uint64_t)read_le32(p) | ((uint64_t)read_le32(p + 4) << 32);
}

/* ------------------------------------------------------------ tests */
static void test_target_round_trip(void) {
    reset_test_state();
    NvnAsagiriTarget target;
    memset(&target, 0xA5, sizeof target);
    CHECK(nvn_asagiri_target_acquire(NVN_ASAGIRI_PRESENT_TARGET_NAME, &target) == 1);
    CHECK(mock_target_acquire_calls == 1);
    CHECK(mock_target_acquire_request.size == (uint32_t)sizeof(asagiri_target));
    CHECK(mock_target_acquire_request.version == ASAGIRI_INTERFACE_VERSION);
    CHECK(mock_target_acquire_request.name != NULL);
    CHECK(mock_target_acquire_request.name && strcmp(mock_target_acquire_request.name, "present") == 0);
    CHECK(target.name && strcmp(target.name, "present") == 0);
    CHECK(target.image == 0x7101ull);
    CHECK(target.semaphore == 0x7102ull);
    CHECK(target.layout == 7u);
    CHECK(target.width == 1920u && target.height == 1080u);
    CHECK(target_seen_pm_depth[0] == 0 && target_seen_vk_depth[0] == 0);
    CHECK(nvn_asagiri_fallen_back() == 0);

    target.layout = 9u;
    nvn_asagiri_target_release(&target);
    CHECK(mock_target_release_calls == 1);
    CHECK(mock_target_release_request.size == (uint32_t)sizeof(asagiri_target));
    CHECK(mock_target_release_request.version == ASAGIRI_INTERFACE_VERSION);
    CHECK(mock_target_release_request.name && strcmp(mock_target_release_request.name, "present") == 0);
    CHECK(mock_target_release_request.image == 0x7101ull);
    CHECK(mock_target_release_request.semaphore == 0x7102ull);
    CHECK(mock_target_release_request.layout == 9u);
    CHECK(mock_target_release_request.width == 1920u && mock_target_release_request.height == 1080u);
    CHECK(target_seen_pm_depth[1] == 0 && target_seen_vk_depth[1] == 0);
    CHECK(mock_pm_lock_depth == 0 && mock_vk_lock_depth == 0);

    reset_test_state();
    CHECK(nvn_asagiri_target_acquire("present", NULL) == 0);
    CHECK(nvn_asagiri_target_acquire(NULL, &target) == 0);
    CHECK(mock_target_acquire_calls == 0);
}

static void test_emit_effect_point(void) {
    NvnAsagiriBuffer buf = {0};
    CHECK(nvn_asagiri_emit_effect_point(&buf, "post_lit_ao") == 1);
    CHECK(buf.used == 40u && buf.ops == 1u);
    if (buf.data && buf.used == 40u) {
        const uint8_t* p = buf.data;
        CHECK(read_le32(p + 0) == NVN_ASAGIRI_OP_EFFECT_POINT);
        CHECK(read_le32(p + 0) == 0x100u);
        CHECK(read_le32(p + 4) == 24u);
        CHECK(read_le32(p + 8) == 24u);
        CHECK(read_le32(p + 12) == 0u);
        CHECK(read_le32(p + 16) == 11u);
        CHECK(read_le32(p + 20) == 0u);
        CHECK(memcmp(p + 24, "post_lit_ao", 11) == 0);
        const uint8_t pad[5] = {0};
        CHECK(memcmp(p + 35, pad, sizeof pad) == 0);
    }
    NvnAsagiriBuffer empty = buf;
    CHECK(nvn_asagiri_emit_effect_point(NULL, "post_lit_ao") == 0);
    CHECK(nvn_asagiri_emit_effect_point(&empty, NULL) == 0);
    CHECK(nvn_asagiri_emit_effect_point(&empty, "") == 0);
    CHECK(empty.data == buf.data && empty.used == buf.used && empty.ops == buf.ops);
    nvn_asagiri_buffer_free(&buf);
}

static void test_emit_bind_target_name(void) {
    NvnAsagiriBuffer buf = {0};
    const uint64_t texture = 0x1122334455667788ull;
    const uint32_t generation = 0x99aabbccu;
    CHECK(nvn_asagiri_emit_bind_target_name(&buf, texture, generation, "present") == 1);
    CHECK(buf.used == 40u && buf.ops == 1u);
    if (buf.data && buf.used == 40u) {
        const uint8_t* p = buf.data;
        CHECK(read_le32(p + 0) == NVN_ASAGIRI_OP_BIND_TARGET_NAME);
        CHECK(read_le32(p + 0) == 0x101u);
        CHECK(read_le32(p + 4) == 24u);
        CHECK(read_le32(p + 8) == 24u);
        CHECK(read_le32(p + 12) == 0u);
        CHECK(read_le64(p + 16) == texture);
        CHECK(read_le32(p + 24) == generation);
        CHECK(read_le32(p + 28) == 7u);
        CHECK(memcmp(p + 32, "present", 7) == 0);
        CHECK(p[39] == 0u);
    }
    NvnAsagiriBuffer empty = buf;
    CHECK(nvn_asagiri_emit_bind_target_name(NULL, texture, generation, "present") == 0);
    CHECK(nvn_asagiri_emit_bind_target_name(&empty, texture, generation, NULL) == 0);
    CHECK(nvn_asagiri_emit_bind_target_name(&empty, texture, generation, "") == 0);
    CHECK(empty.data == buf.data && empty.used == buf.used && empty.ops == buf.ops);
    nvn_asagiri_buffer_free(&buf);
}

static void test_target_unsupported_fallback(void) {
    reset_test_state();
    CHECK(submit_one_frame(1) == 1);
    const uint64_t frame_number = mock_submission.frame_number;
    mock_info.callbacks.submission_done(NULL, mock_submission.sync_token);
    mock_info.callbacks.frame_done(NULL, frame_number);
    mock_log_calls = 0;
    mock_target_acquire_result = ASAGIRI_RESULT_UNSUPPORTED;
    CHECK(nvn_asagiri_present_frame(NULL) == 0);
    CHECK(mock_target_acquire_calls == 1);
    CHECK(mock_target_release_calls == 0);
    CHECK(mock_vk_present_external_calls == 0);
    CHECK(nvn_asagiri_fallen_back() == 0);
    CHECK(mock_log_calls == 1);

    NvnAsagiriTarget target;
    memset(&target, 0x5A, sizeof target);
    CHECK(nvn_asagiri_target_acquire(NVN_ASAGIRI_PRESENT_TARGET_NAME, &target) == 0);
    CHECK(mock_target_acquire_calls == 2);
    CHECK(mock_target_release_calls == 0);
    CHECK(nvn_asagiri_fallen_back() == 0);
    CHECK(mock_log_calls == 1);
    CHECK(target.image == 0 && target.semaphore == 0 && target.layout == 0 && target.width == 0 && target.height == 0);
}

static uint64_t wake_frame_number;
static void wake_on_pc_wait(void) { mock_info.callbacks.frame_done(NULL, wake_frame_number); }

static void test_frame_done_handoff(void) {
    reset_test_state();
    CHECK(submit_one_frame(1) == 1);
    CHECK(mock_submit_calls == 1);
    CHECK(mock_submission.is_frame_last == 1);
    CHECK(mock_submission.targets != NULL && mock_submission.target_count == 1);
    const asagiri_submission_target* present_target = mock_submission.targets;
    if (present_target) {
        CHECK(present_target->size == (uint32_t)sizeof(asagiri_submission_target));
        CHECK(present_target->version == ASAGIRI_INTERFACE_VERSION);
        CHECK(present_target->name && strcmp(present_target->name, "present") == 0);
        CHECK(present_target->entry_layout == (uint32_t)VK_IMAGE_LAYOUT_UNDEFINED);
        CHECK(present_target->exit_layout == (uint32_t)VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    }
    const uint64_t frame_number = mock_submission.frame_number;
    CHECK(frame_number != 0ull);

    /* submission_done removes the in-flight entry; the pending present must survive it. */
    mock_info.callbacks.submission_done(NULL, mock_submission.sync_token);
    CHECK(g_asagiri_in_flight == NULL);
    mock_info.callbacks.frame_done(NULL, frame_number + 100u);
    CHECK(mock_pc_signal_calls == 0 && mock_pc_broadcast_calls == 0);
    mock_info.callbacks.frame_done(NULL, frame_number);
    CHECK(mock_pc_signal_calls == 1);
    CHECK(mock_pc_last_cond == &g_asagiri_present_cv);
    CHECK(asagiri_present_wait(frame_number) == 1);
    CHECK(mock_pc_wait_calls == 0);
    CHECK(asagiri_present_wait(frame_number) == 0);

    reset_test_state();
    CHECK(submit_one_frame(1) == 1);
    const uint64_t frame2 = mock_submission.frame_number;
    CHECK(frame2 == frame_number + 1ull);
    mock_info.callbacks.submission_done(NULL, mock_submission.sync_token);
    wake_frame_number = frame2;
    mock_pc_wait_hook = wake_on_pc_wait;
    CHECK(asagiri_present_wait(frame2) == 1);
    mock_pc_wait_hook = NULL;
    CHECK(mock_pc_wait_calls == 1);
    CHECK(mock_pc_signal_calls == 1);
}

static void test_submit_present_bind(void) {
    reset_test_state();
    CHECK(submit_one_frame(1) == 1);
    CHECK(mock_submit_calls == 1);
    CHECK(mock_submission.command_list_count == 1);
    CHECK(mock_stream_length == 48u);
    if (mock_stream_length == 48u) {
        const uint8_t* p = mock_stream;
        CHECK(read_le32(p + 0) == NVN_ASAGIRI_OP_BIND_TARGET_NAME);
        CHECK(read_le32(p + 4) == 24u);
        CHECK(read_le32(p + 8) == 24u);
        CHECK(read_le32(p + 12) == 0u);
        CHECK(read_le64(p + 16) == TEST_PRESENT_TEXTURE);
        CHECK(read_le32(p + 24) == TEST_PRESENT_GENERATION);
        CHECK(read_le32(p + 28) == 7u);
        CHECK(memcmp(p + 32, "present", 7) == 0);
        CHECK(p[39] == 0u);
        for (uint32_t i = 40u; i < 48u; i++) CHECK(p[i] == 0x5au);
    }
    const uint64_t frame_number = mock_submission.frame_number;
    mock_info.callbacks.submission_done(NULL, mock_submission.sync_token);
    mock_info.callbacks.frame_done(NULL, frame_number);
    CHECK(asagiri_present_wait(frame_number) == 1);
    CHECK(nvn_asagiri_fallen_back() == 0);
}

static void test_present_frame_path(void) {
    reset_test_state();
    CHECK(submit_one_frame(1) == 1);
    const uint64_t frame_number = mock_submission.frame_number;
    mock_info.callbacks.submission_done(NULL, mock_submission.sync_token);
    mock_info.callbacks.frame_done(NULL, frame_number);
    CHECK(nvn_asagiri_present_frame(NULL) == 1);
    CHECK(mock_target_acquire_calls == 1);
    CHECK(mock_target_acquire_request.name && strcmp(mock_target_acquire_request.name, "present") == 0);
    CHECK(mock_vk_present_external_calls == 1);
    CHECK(mock_vk_present_external_image == (VkImage)0x7101ull);
    CHECK(mock_vk_present_external_semaphore == (VkSemaphore)0x7102ull);
    CHECK(mock_vk_present_external_layout == 7u);
    CHECK(mock_vk_present_external_width == 1920u && mock_vk_present_external_height == 1080u);
    CHECK(mock_vk_present_external_transform == 0u && mock_vk_present_external_game == 1);
    CHECK(mock_target_release_calls == 1);
    CHECK(mock_target_release_request.layout == (uint32_t)VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    CHECK(mock_pm_lock_depth == 0 && mock_vk_lock_depth == 0);
}

static int wait_saw_active_calls;
static uint64_t present_wait_frame_number;
static void present_wait_hook(void) {
    wait_saw_active_calls = g_asagiri_active_calls;
    mock_info.callbacks.frame_done(NULL, present_wait_frame_number);
}

static void test_present_frame_enters_call(void) {
    reset_test_state();
    CHECK(submit_one_frame(1) == 1);
    present_wait_frame_number = mock_submission.frame_number;
    mock_info.callbacks.submission_done(NULL, mock_submission.sync_token);
    wait_saw_active_calls = 0;
    mock_pc_wait_hook = present_wait_hook;
    CHECK(nvn_asagiri_present_frame(NULL) == 1);
    mock_pc_wait_hook = NULL;
    CHECK(wait_saw_active_calls == 1);
    CHECK(g_asagiri_active_calls == 0);
    CHECK(mock_target_release_calls == 1);
    CHECK(mock_vk_finish_calls == 1);
    CHECK(mock_vk_finish_lock_depth == 1);
    CHECK(mock_pm_lock_depth == 0 && mock_vk_lock_depth == 0);
}

static int release_saw_present_calls, release_saw_finish_calls, release_saw_finish_lock_depth;
static void release_order_hook(int release) {
    if (!release) return;
    release_saw_present_calls = mock_vk_present_external_calls;
    release_saw_finish_calls = mock_vk_finish_calls;
    release_saw_finish_lock_depth = mock_vk_finish_lock_depth;
}

static void test_present_frame_waits_before_release(void) {
    reset_test_state();
    mock_target_hook = release_order_hook;
    release_saw_present_calls = release_saw_finish_calls = 0;
    release_saw_finish_lock_depth = -1;
    CHECK(submit_one_frame(1) == 1);
    const uint64_t frame_number = mock_submission.frame_number;
    mock_info.callbacks.submission_done(NULL, mock_submission.sync_token);
    mock_info.callbacks.frame_done(NULL, frame_number);
    CHECK(nvn_asagiri_present_frame(NULL) == 1);
    CHECK(mock_vk_present_external_calls == 1);
    CHECK(mock_vk_finish_calls == 1);
    CHECK(mock_vk_finish_lock_depth == 1);
    CHECK(mock_target_release_calls == 1);
    CHECK(release_saw_present_calls == 1);
    CHECK(release_saw_finish_calls == 1);
    CHECK(release_saw_finish_lock_depth == 1);

    reset_test_state();
    mock_target_hook = release_order_hook;
    mock_vk_present_external_result = 0;
    release_saw_present_calls = release_saw_finish_calls = 0;
    release_saw_finish_lock_depth = -1;
    CHECK(submit_one_frame(1) == 1);
    const uint64_t frame_number2 = mock_submission.frame_number;
    mock_info.callbacks.submission_done(NULL, mock_submission.sync_token);
    mock_info.callbacks.frame_done(NULL, frame_number2);
    CHECK(nvn_asagiri_present_frame(NULL) == 0);
    CHECK(mock_vk_present_external_calls == 1);
    CHECK(mock_vk_finish_calls == 0);
    CHECK(mock_target_release_calls == 1);
    CHECK(release_saw_present_calls == 1);
    CHECK(release_saw_finish_calls == 0);
}

static int shutdown_during_wait_calls;
static void shutdown_on_pc_wait(void) {
    if (shutdown_during_wait_calls++ == 0) nvn_asagiri_shutdown();
}

static void test_present_wait_shutdown(void) {
    reset_test_state();
    CHECK(submit_one_frame(1) == 1);
    const uint64_t frame_number = mock_submission.frame_number;
    mock_info.callbacks.submission_done(NULL, mock_submission.sync_token);
    CHECK(g_asagiri_pending_presents != NULL);
    shutdown_during_wait_calls = 0;
    mock_pc_wait_hook = shutdown_on_pc_wait;
    CHECK(asagiri_present_wait(frame_number) == 0);
    mock_pc_wait_hook = NULL;
    CHECK(shutdown_during_wait_calls == 1);
    CHECK(mock_pc_wait_calls == 1);
    CHECK(g_asagiri_pending_presents == NULL);
    CHECK(nvn_asagiri_active() == 0);
    CHECK(mock_pm_lock_depth == 0 && mock_vk_lock_depth == 0);
}

int main(void) {
    set_vulkan_handles();
    start_asagiri();
    test_target_round_trip();
    test_emit_effect_point();
    test_emit_bind_target_name();
    test_target_unsupported_fallback();
    test_frame_done_handoff();
    test_submit_present_bind();
    test_present_frame_path();
    test_present_frame_enters_call();
    test_present_frame_waits_before_release();
    test_present_wait_shutdown();
    nvn_asagiri_shutdown();
    CHECK(nvn_asagiri_active() == 0);
    if (failures) {
        printf("%d failures\n", failures);
        return 1;
    }
    printf("nvn_asagiri_targets: ok\n");
    return 0;
}
#else
int main(void) {
    printf("nvn_asagiri_targets: SNX_HAVE_ASAGIRI is not set\n");
    return 0;
}
#endif
