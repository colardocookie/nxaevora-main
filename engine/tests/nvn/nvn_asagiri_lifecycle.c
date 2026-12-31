/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* The Asagiri instance lifecycle (gpu/nvn/nvn_asagiri.c): the native switch, creation, the create_info fields, the
   stub callbacks, the failure fallback and destruction, with mocks for asagiri_create and asagiri_destroy. */
#include "nx/gpu/nvn/nvn_asagiri.h"
#include <stdio.h>

#if defined(SNX_HAVE_ASAGIRI) && SNX_HAVE_ASAGIRI
#include <asagiri/asagiri.h>
#include <string.h>

/* Shorter shutdown wait bound so the timeout test does not sleep. */
#define NVN_ASAGIRI_SHUTDOWN_WAIT_LIMIT 1
#define NVN_ASAGIRI_SHUTDOWN_WAIT_MS 0
#define NVN_ASAGIRI_SHUTDOWN_WAIT_NS 0

static int failures;
#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                                     \
            failures++;                                                                                                \
        }                                                                                                             \
    } while (0)

static int mock_create_calls, mock_destroy_calls;
static asagiri_result mock_create_result;
static asagiri_create_info mock_info;
static asagiri* mock_created;
static asagiri* mock_destroyed;
static int mock_instance_marker;
static void (*mock_destroy_hook)(asagiri* instance);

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
    CHECK(!nvn_asagiri_active());
    mock_destroy_calls++;
    mock_destroyed = instance;
    if (mock_destroy_hook) mock_destroy_hook(instance);
    return ASAGIRI_RESULT_OK;
}

asagiri_result asagiri_submission_submit(asagiri* instance, const asagiri_submission* submission,
                                         const char** out_reason) {
    (void)instance;
    (void)submission;
    (void)out_reason;
    return ASAGIRI_RESULT_OK;
}

/* The shared header defines a fixed VK_SUCCESS submit mock. Rename it so this test can drive the result. */
#define vk_submit_external_cbs asagiri_lifecycle_unused_submit
#define NVN_ASAGIRI_SHUTDOWN_WAIT_LIMIT 1
#include "nvn_asagiri_test_mocks.h"
#undef vk_submit_external_cbs

void vk_finish(void) {}

static VkPhysicalDeviceMemoryProperties mock_memory_properties;
static int mock_memory_properties_calls;

void vmaGetMemoryProperties(VmaAllocator allocator, const VkPhysicalDeviceMemoryProperties** out_properties) {
    (void)allocator;
    mock_memory_properties_calls++;
    if (out_properties) *out_properties = &mock_memory_properties;
}

static VkResult mock_submit_result;
static int mock_submit_calls;
static uint32_t mock_submit_count;
static VkCommandBuffer mock_submit_cb;
static VkFence mock_submit_fence;

VkResult vk_submit_external_cbs(const VkCommandBuffer* cbs, u32 count, VkFence fence);
VkResult vk_submit_external_cbs(const VkCommandBuffer* cbs, u32 count, VkFence fence) {
    mock_submit_calls++;
    mock_submit_count = count;
    mock_submit_cb = (cbs && count) ? cbs[0] : VK_NULL_HANDLE;
    mock_submit_fence = fence;
    return mock_submit_result;
}

static int mock_fence_destroy_calls;

static void lifecycle_vk_destroy_fence(VkDevice device, VkFence fence, const VkAllocationCallbacks* alloc) {
    (void)device;
    (void)fence;
    (void)alloc;
    mock_fence_destroy_calls++;
}

static void test_note_atomic_store(const void* ptr);
#define __atomic_store_n(ptr, val, order) \
    (test_note_atomic_store((const void*)(ptr)), __atomic_store_n((ptr), (val), (order)))
#include "nx/gpu/nvn/nvn_asagiri.c"
#undef __atomic_store_n

static int mock_instance_store_calls, mock_active_store_calls, mock_instance_stores_before_active;
static asagiri* mock_active_store_instance;

static void test_note_atomic_store(const void* ptr) {
    if (ptr == (const void*)&g_asagiri_instance) {
        mock_instance_store_calls++;
    } else if (ptr == (const void*)&g_asagiri_active) {
        mock_active_store_calls++;
        mock_instance_stores_before_active = mock_instance_store_calls;
        mock_active_store_instance = __atomic_load_n(&g_asagiri_instance, __ATOMIC_ACQUIRE);
    }
}

static int mock_destroy_saw_active_closed, mock_destroy_saw_instance_null;

static void check_destroy_state(asagiri* instance) {
    (void)instance;
    mock_destroy_saw_active_closed = __atomic_load_n(&g_asagiri_active, __ATOMIC_ACQUIRE) == 0;
    mock_destroy_saw_instance_null = __atomic_load_n(&g_asagiri_instance, __ATOMIC_ACQUIRE) == NULL;
}

static int lifecycle_gate_bad;

static void lifecycle_gate_hook(void) {
    if (__atomic_load_n(&g_asagiri_active_submissions, __ATOMIC_SEQ_CST) != 1) lifecycle_gate_bad = 1;
}

static void set_host_memory_default(void) {
    memset(&mock_memory_properties, 0, sizeof mock_memory_properties);
    mock_memory_properties.memoryTypeCount = 1u;
    mock_memory_properties.memoryTypes[0].propertyFlags =
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
}

static void set_vulkan_handles(void) {
    memset(&g_vk, 0, sizeof g_vk);
    memset(&g_vk.dev, 0x5a, sizeof g_vk.dev);
    memset(&g_vk.gfx, 0x5a, sizeof g_vk.gfx);
    g_vk.gfx_family = 7u;
    set_host_memory_default();
}

static void setup_start_mocks(void) {
    g_nvn_asagiri_native = 1;
    mock_create_calls = 0;
    mock_destroy_calls = 0;
    mock_create_result = ASAGIRI_RESULT_OK;
    mock_created = NULL;
    mock_destroyed = NULL;
    memset(&mock_info, 0, sizeof mock_info);
}

static void test_native_off(void) {
    g_nvn_asagiri_native = 0;
    mock_create_calls = 0;
    mock_create_result = ASAGIRI_RESULT_OK;
    CHECK(nvn_asagiri_start() == 1);
    CHECK(mock_create_calls == 0);
    CHECK(nvn_asagiri_active() == 0);
}

static int event_calls;
static void shutdown_during_event(void) {
    event_calls++;
    CHECK(g_asagiri_active_calls == 1);
    nvn_asagiri_shutdown();
    CHECK(!mock_destroy_calls && g_asagiri_shutting_down);
}

static void test_create_and_shutdown(void) {
    g_nvn_asagiri_native = 1;
    mock_create_calls = 0;
    mock_destroy_calls = 0;
    mock_create_result = ASAGIRI_RESULT_OK;
    mock_created = NULL;
    mock_destroyed = NULL;
    memset(&mock_info, 0, sizeof mock_info);
    mock_instance_store_calls = mock_active_store_calls = mock_instance_stores_before_active = 0;
    mock_active_store_instance = NULL;
    CHECK(nvn_asagiri_start() == 1);
    CHECK(mock_create_calls == 1);
    CHECK(nvn_asagiri_active() == 1);
    CHECK(mock_instance_store_calls >= 1);
    CHECK(mock_active_store_calls == 1);
    CHECK(mock_instance_stores_before_active >= 1);
    CHECK(mock_active_store_instance == mock_created);
    CHECK(mock_info.size == sizeof(asagiri_create_info));
    CHECK(mock_info.version == ASAGIRI_INTERFACE_VERSION);
    CHECK(mock_info.device == (asagiri_vulkan_handle)(uintptr_t)g_vk.dev);
    CHECK(mock_info.queue == (asagiri_vulkan_handle)(uintptr_t)g_vk.gfx);
    CHECK(mock_info.queue_family_index == (uint32_t)g_vk.gfx_family);
    CHECK(mock_info.host_memory_type_index == 0u);
    CHECK(mock_info.host_memory_coherent == 1u);
    CHECK(mock_memory_properties_calls >= 1);
    CHECK(mock_info.settings.size == sizeof(asagiri_settings));
    CHECK(mock_info.settings.version == ASAGIRI_INTERFACE_VERSION);
    CHECK(mock_info.settings.flags == 0u);
    CHECK(mock_info.callbacks.size == sizeof(asagiri_callbacks));
    CHECK(mock_info.callbacks.version == ASAGIRI_INTERFACE_VERSION);
    CHECK(mock_info.callbacks.memory_find != NULL);
    CHECK(mock_info.callbacks.memory_find_run != NULL);
    CHECK(mock_info.callbacks.memory_find_run == asagiri_cb_memory_find_run);
    CHECK(mock_info.callbacks.object_find != NULL);
    CHECK(mock_info.callbacks.shader_get != NULL);
    CHECK(mock_info.callbacks.submission_done != NULL);
    CHECK(mock_info.callbacks.frame_done != NULL);
    CHECK(mock_info.callbacks.effect_point != NULL);
    CHECK(mock_info.callbacks.log != NULL);
    CHECK(mock_info.callbacks.command_buffers_ready != NULL);
    CHECK(mock_info.callbacks.submit_readback != NULL);
    CHECK(mock_info.callbacks.range_gpu_written != NULL);
    CHECK(mock_info.user_data == NULL);
    CHECK(mock_info.callbacks.memory_find(NULL, 0x1000u, 0x10u) == NULL);
    uint64_t find_run_length = 1u;
    CHECK(mock_info.callbacks.memory_find_run(NULL, 0u, 0x10u, &find_run_length) == NULL);
    CHECK(find_run_length == 0u);
    CHECK(!mock_info.callbacks.object_find(NULL, 0x1000u, 1u, NULL));
    CHECK(mock_info.callbacks.shader_get(NULL, 0x1000u, 1u, 0u, NULL) == ASAGIRI_RESULT_INVALID_ARGUMENT);
    mock_info.callbacks.submission_done(NULL, 1u);
    mock_info.callbacks.frame_done(NULL, 1u);
    mock_info.callbacks.effect_point(NULL, "target", 0u, NULL, 0u);
    const int log_before = mock_log_calls;
    mock_info.callbacks.log(NULL, ASAGIRI_LOG_INFO, "info");
    mock_info.callbacks.log(NULL, ASAGIRI_LOG_WARNING, "warning");
    mock_info.callbacks.log(NULL, ASAGIRI_LOG_ERROR, NULL);
    CHECK(mock_log_calls == log_before + 3);
    AsagiriInFlight* in_flight = calloc(1, sizeof *in_flight);
    CHECK(in_flight != NULL);
    if (in_flight) {
        in_flight->sync_token = 1u;
        in_flight->fence = (VkFence)(uintptr_t)0x9999;
        asagiri_in_flight_add(in_flight);
        mock_info.callbacks.command_buffers_ready(NULL, 1u, NULL, 0u);
        mock_info.callbacks.submission_done(NULL, 1u);
    }
    /* Simulate shutdown racing each callback. The timeout keeps admission closed. */
    mock_object_event_hook = shutdown_during_event;
    nvn_asagiri_object_changed(NVN_OBJ_TEXTURE, 1, 1);
    CHECK(event_calls == 1 && !g_asagiri_active_calls);
    nvn_asagiri_object_changed(NVN_OBJ_TEXTURE, 1, 1);
    nvn_asagiri_object_removed(NVN_OBJ_TEXTURE, 1, 1);
    CHECK(event_calls == 1);
    asagiri_active_store(1);
    __atomic_store_n(&g_asagiri_shutting_down, 0, __ATOMIC_SEQ_CST);
    nvn_asagiri_object_removed(NVN_OBJ_TEXTURE, 1, 1);
    CHECK(event_calls == 2 && !g_asagiri_active_calls);
    mock_object_event_hook = NULL;

    AsagiriInFlight* pending = calloc(1, sizeof *pending);
    pending->arena = asagiri_arena_chunk_new(8);
    pending->fence = (VkFence)(uintptr_t)1;
    asagiri_in_flight_add(pending);
    g_asagiri_current_submission = pending;
    asagiri_shaders_retire(calloc(1, sizeof(AsagiriShaderEntry)));
    CHECK(g_asagiri_retired_shaders);
    mock_destroy_saw_active_closed = mock_destroy_saw_instance_null = 0;
    mock_destroy_hook = check_destroy_state;
    nvn_asagiri_shutdown();
    CHECK(mock_destroy_calls == 1);
    CHECK(mock_destroyed == mock_created);
    CHECK(mock_fences_destroyed == 2 && !g_asagiri_current_submission);
    CHECK(!g_asagiri_in_flight && !g_asagiri_retired_shaders);
    CHECK(mock_destroy_saw_active_closed == 1);
    CHECK(mock_destroy_saw_instance_null == 1);
    CHECK(nvn_asagiri_active() == 0);
    mock_destroy_hook = NULL;
    nvn_asagiri_shutdown();
    CHECK(mock_destroy_calls == 1);
}

static void test_create_failure(void) {
    g_nvn_asagiri_native = 1;
    mock_create_calls = 0;
    mock_destroy_calls = 0;
    mock_create_result = ASAGIRI_RESULT_UNSUPPORTED;
    CHECK(nvn_asagiri_start() == 1);
    CHECK(mock_create_calls == 1);
    CHECK(nvn_asagiri_active() == 0);
    nvn_asagiri_shutdown();
    CHECK(mock_destroy_calls == 0);
}

static void test_object_event_gate(void) {
    g_nvn_asagiri_native = 1;
    mock_create_calls = 0;
    mock_destroy_calls = 0;
    mock_create_result = ASAGIRI_RESULT_OK;
    mock_created = NULL;
    mock_destroyed = NULL;
    CHECK(nvn_asagiri_start() == 1);
    CHECK(nvn_asagiri_active() == 1);
    mock_object_changed_calls = 0;
    mock_object_removed_calls = 0;
    lifecycle_gate_bad = 0;
    mock_object_event_hook = lifecycle_gate_hook;
    nvn_asagiri_object_changed(NVN_OBJ_TEXTURE, 0x1800u, 2u);
    nvn_asagiri_object_removed(NVN_OBJ_TEXTURE, 0x1800u, 2u);
    CHECK(mock_object_changed_calls == 1 && mock_object_removed_calls == 1);
    CHECK(lifecycle_gate_bad == 0);
    CHECK(__atomic_load_n(&g_asagiri_active_submissions, __ATOMIC_SEQ_CST) == 0);
    mock_object_event_hook = NULL;
    mock_destroy_hook = NULL;
    nvn_asagiri_shutdown();
    CHECK(mock_destroy_calls == 1);
    CHECK(nvn_asagiri_active() == 0);
}

static void test_host_memory_selection(void) {
    setup_start_mocks();
    memset(&mock_memory_properties, 0, sizeof mock_memory_properties);
    mock_memory_properties.memoryTypeCount = 4u;
    mock_memory_properties.memoryTypes[0].propertyFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
    mock_memory_properties.memoryTypes[1].propertyFlags =
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    mock_memory_properties.memoryTypes[2].propertyFlags =
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
    mock_memory_properties.memoryTypes[3].propertyFlags =
        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
    CHECK(nvn_asagiri_start() == 1);
    CHECK(mock_create_calls == 1);
    CHECK(mock_info.host_memory_type_index == 2u);
    CHECK(mock_info.host_memory_coherent == 0u);
    CHECK(nvn_asagiri_active() == 1);
    nvn_asagiri_shutdown();
    CHECK(nvn_asagiri_active() == 0);

    setup_start_mocks();
    memset(&mock_memory_properties, 0, sizeof mock_memory_properties);
    mock_memory_properties.memoryTypeCount = 3u;
    mock_memory_properties.memoryTypes[0].propertyFlags =
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    mock_memory_properties.memoryTypes[1].propertyFlags =
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    mock_memory_properties.memoryTypes[2].propertyFlags =
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    CHECK(nvn_asagiri_start() == 1);
    CHECK(mock_create_calls == 1);
    CHECK(mock_info.host_memory_type_index == 1u);
    CHECK(mock_info.host_memory_coherent == 1u);
    nvn_asagiri_shutdown();

    setup_start_mocks();
    memset(&mock_memory_properties, 0, sizeof mock_memory_properties);
    mock_memory_properties.memoryTypeCount = 2u;
    mock_memory_properties.memoryTypes[0].propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    mock_memory_properties.memoryTypes[1].propertyFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
    CHECK(nvn_asagiri_start() == 1);
    CHECK(mock_create_calls == 1);
    CHECK(mock_info.host_memory_type_index == 1u);
    CHECK(mock_info.host_memory_coherent == 0u);
    nvn_asagiri_shutdown();

    setup_start_mocks();
    memset(&mock_memory_properties, 0, sizeof mock_memory_properties);
    mock_memory_properties.memoryTypeCount = 1u;
    mock_memory_properties.memoryTypes[0].propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    const int log_before = mock_log_calls;
    CHECK(nvn_asagiri_start() == 1);
    CHECK(mock_create_calls == 0);
    CHECK(nvn_asagiri_active() == 0);
    CHECK(mock_log_calls > log_before);
    set_host_memory_default();
}

static void test_submit_readback(void) {
    set_host_memory_default();
    setup_start_mocks();
    vkDestroyFence = lifecycle_vk_destroy_fence;
    mock_fence_destroy_calls = 0;
    CHECK(nvn_asagiri_start() == 1);
    CHECK(mock_info.callbacks.submit_readback != NULL);
    asagiri_submit_readback_fn cb = mock_info.callbacks.submit_readback;
    if (!cb) {
        nvn_asagiri_shutdown();
        return;
    }
    const asagiri_vulkan_handle cb_handle = (asagiri_vulkan_handle)(uintptr_t)0x7777;
    const asagiri_vulkan_handle fence_handle = (asagiri_vulkan_handle)(uintptr_t)0x8888;

    mock_submit_calls = 0;
    CHECK(cb(NULL, 0u, fence_handle) == ASAGIRI_RESULT_INVALID_ARGUMENT);
    CHECK(cb(NULL, cb_handle, 0u) == ASAGIRI_RESULT_INVALID_ARGUMENT);
    CHECK(mock_submit_calls == 0);

    const VkDevice saved_dev = g_vk.dev;
    const VkQueue saved_gfx = g_vk.gfx;
    g_vk.dev = VK_NULL_HANDLE;
    CHECK(cb(NULL, cb_handle, fence_handle) == ASAGIRI_RESULT_UNSUPPORTED);
    g_vk.dev = saved_dev;
    g_vk.gfx = VK_NULL_HANDLE;
    CHECK(cb(NULL, cb_handle, fence_handle) == ASAGIRI_RESULT_UNSUPPORTED);
    g_vk.gfx = saved_gfx;

    mock_submit_result = VK_SUCCESS;
    mock_submit_count = 0u;
    mock_submit_cb = VK_NULL_HANDLE;
    mock_submit_fence = VK_NULL_HANDLE;
    CHECK(cb(NULL, cb_handle, fence_handle) == ASAGIRI_RESULT_OK);
    CHECK(mock_submit_calls == 1);
    CHECK(mock_submit_count == 1u);
    CHECK(mock_submit_cb == (VkCommandBuffer)(uintptr_t)cb_handle);
    CHECK(mock_submit_fence == (VkFence)(uintptr_t)fence_handle);
    CHECK(mock_fence_destroy_calls == 0);

    mock_submit_result = VK_ERROR_OUT_OF_HOST_MEMORY;
    CHECK(cb(NULL, cb_handle, fence_handle) == ASAGIRI_RESULT_OUT_OF_MEMORY);
    mock_submit_result = VK_ERROR_OUT_OF_DEVICE_MEMORY;
    CHECK(cb(NULL, cb_handle, fence_handle) == ASAGIRI_RESULT_OUT_OF_MEMORY);
    mock_submit_result = VK_ERROR_UNKNOWN;
    CHECK(cb(NULL, cb_handle, fence_handle) == ASAGIRI_RESULT_UNSUPPORTED);
    CHECK(mock_fence_destroy_calls == 0);
    mock_submit_result = VK_SUCCESS;
    nvn_asagiri_shutdown();
}

static void test_range_gpu_written(void) {
    set_host_memory_default();
    setup_start_mocks();
    CHECK(nvn_asagiri_start() == 1);
    CHECK(mock_info.callbacks.range_gpu_written != NULL);
    asagiri_range_gpu_written_fn cb = mock_info.callbacks.range_gpu_written;
    if (!cb) {
        nvn_asagiri_shutdown();
        return;
    }
    mock_own_reset();

    /* A valid range invalidates the legacy caches and traps each mapped run under vk_lock. */
    int log_before = mock_log_calls;
    cb(NULL, 0x1000u, 0x100u);
    CHECK(mock_gpu_mem_written_calls == 1);
    CHECK(mock_gpu_mem_written_addr[0] == 0x1000u && mock_gpu_mem_written_size[0] == 0x100u);
    CHECK(mock_own_begin_calls == 1);
    CHECK(mock_own_begin_addr == 0x1000u && mock_own_begin_size == 0x100u);
    CHECK(mock_own_begin_res == (void*)&g_asagiri_own_res);
    CHECK(mock_own_begin_res_off == 0x1000u);
    CHECK(mock_own_begin_lock_depth == 1 && mock_vk_lock_depth == 0);
    CHECK(mock_log_calls == log_before);

    /* Zero and overflow inputs are refused with one warning and change nothing. */
    mock_own_reset();
    log_before = mock_log_calls;
    cb(NULL, 0u, 0x100u);
    CHECK(mock_log_calls == log_before + 1);
    cb(NULL, 0x1000u, 0u);
    CHECK(mock_log_calls == log_before + 2);
    cb(NULL, 0x1000u, UINT64_MAX - 0x1000u + 1u);
    CHECK(mock_log_calls == log_before + 3);
    CHECK(mock_gpu_mem_written_calls == 0 && mock_own_begin_calls == 0);

    /* Without traps the callback logs once and leaves the explicit reads as the fallback. */
    mock_own_reset();
    mock_own_traps = 0;
    log_before = mock_log_calls;
    cb(NULL, 0x2000u, 0x100u);
    cb(NULL, 0x3000u, 0x100u);
    CHECK(mock_log_calls == log_before + 1);
    CHECK(mock_gpu_mem_written_calls == 2 && mock_own_begin_calls == 0);
    CHECK(mock_gpu_mem_written_addr[0] == 0x2000u && mock_gpu_mem_written_size[0] == 0x100u);
    CHECK(mock_gpu_mem_written_addr[1] == 0x3000u && mock_gpu_mem_written_size[1] == 0x100u);

    /* A refused trap (own_begin == -1) logs once and creates no trap entry. */
    mock_own_reset();
    mock_own_begin_result = -1;
    log_before = mock_log_calls;
    cb(NULL, 0x4000u, 0x100u);
    cb(NULL, 0x5000u, 0x100u);
    CHECK(mock_log_calls == log_before + 1);
    CHECK(mock_gpu_mem_written_calls == 2 && mock_own_begin_calls == 2);
    CHECK(mock_gpu_mem_written_addr[0] == 0x4000u && mock_gpu_mem_written_size[0] == 0x100u);
    CHECK(mock_gpu_mem_written_addr[1] == 0x5000u && mock_gpu_mem_written_size[1] == 0x100u);
    CHECK(mock_own_begin_lock_depth == 1 && mock_vk_lock_depth == 0);
    nvn_asagiri_shutdown();
}

static void test_shutdown_timeout(void) {
    g_nvn_asagiri_native = 1;
    mock_create_calls = 0;
    mock_destroy_calls = 0;
    mock_create_result = ASAGIRI_RESULT_OK;
    mock_created = NULL;
    mock_destroyed = NULL;
    CHECK(nvn_asagiri_start() == 1);
    CHECK(nvn_asagiri_active() == 1);
    const int destroy_before = mock_destroy_calls;
    const int log_before = mock_log_calls;
    __atomic_store_n(&g_asagiri_active_submissions, 1, __ATOMIC_SEQ_CST);
    nvn_asagiri_shutdown();
    CHECK(mock_destroy_calls == destroy_before);
    CHECK(nvn_asagiri_active() == 0);
    CHECK(__atomic_load_n(&g_asagiri_active, __ATOMIC_ACQUIRE) == 0);
    CHECK(__atomic_load_n(&g_asagiri_instance, __ATOMIC_ACQUIRE) == mock_created);
    CHECK(__atomic_load_n(&g_asagiri_shutting_down, __ATOMIC_SEQ_CST) == 1);
    CHECK(mock_log_calls > log_before);
    mock_object_changed_calls = 0;
    mock_object_removed_calls = 0;
    nvn_asagiri_object_changed(NVN_OBJ_TEXTURE, 0x1000u, 1u);
    nvn_asagiri_object_removed(NVN_OBJ_TEXTURE, 0x1000u, 1u);
    CHECK(mock_object_changed_calls == 0 && mock_object_removed_calls == 0);
}

int main(void) {
    set_vulkan_handles();
    test_native_off();
    test_create_and_shutdown();
    test_create_failure();
    test_object_event_gate();
    test_host_memory_selection();
    test_submit_readback();
    test_range_gpu_written();
    test_shutdown_timeout();
    if (failures) {
        printf("%d failures\n", failures);
        return 1;
    }
    printf("nvn_asagiri_lifecycle: ok\n");
    return 0;
}
#else
int main(void) {
    printf("nvn_asagiri_lifecycle: SNX_HAVE_ASAGIRI is not set\n");
    return 0;
}
#endif
