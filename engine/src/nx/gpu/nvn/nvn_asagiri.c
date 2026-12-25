/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* The Asagiri renderer instance: created at the end of vkr_start and destroyed at exit, and the engine side of the
   frame submission path. The remaining callbacks are stubs until later units. */
#include "nx/gpu/nvn/nvn_asagiri.h"

#if defined(SNX_HAVE_ASAGIRI) && SNX_HAVE_ASAGIRI
#include <asagiri/asagiri.h>
#include <stdlib.h>
#include <time.h>
#include "nx/gpu/vk/vk.h"
#include "nx/runtime/platform/log.h"

extern int g_nvn_asagiri_native; /* defined in nvn_cmdlist.c, set from SNX_ARCEUS_ASAGIRI_NATIVE */

/* Overridable so the timeout test does not wait the full bound. */
#ifndef NVN_ASAGIRI_SHUTDOWN_WAIT_LIMIT
#define NVN_ASAGIRI_SHUTDOWN_WAIT_LIMIT 10000
#endif
#ifndef NVN_ASAGIRI_SHUTDOWN_WAIT_MS
#define NVN_ASAGIRI_SHUTDOWN_WAIT_MS 1
#endif
#ifndef NVN_ASAGIRI_SHUTDOWN_WAIT_NS
#define NVN_ASAGIRI_SHUTDOWN_WAIT_NS 100000
#endif

typedef struct AsagiriInFlight {
    uint64_t sync_token;
    VkFence fence;
    struct AsagiriInFlight* next;
} AsagiriInFlight;

static asagiri* g_asagiri_instance;
static int g_asagiri_active;
static int g_asagiri_fallen_back; /* atomic: 1 after an unsupported submission or serialization failure */
static int g_asagiri_shutting_down; /* atomic: 1 from shutdown until the instance is destroyed */
static int g_asagiri_active_submissions; /* atomic: submissions between admission and return */
static AsagiriInFlight* g_asagiri_in_flight;
static PMutex g_asagiri_in_flight_lock = PMUTEX_INIT;
static uint64_t g_asagiri_sync_token, g_asagiri_frame_number; /* GPU thread only */

/* Gives an active submission a short time to finish. */
static void asagiri_shutdown_wait_step(void) {
#if defined(_WIN32)
    Sleep(NVN_ASAGIRI_SHUTDOWN_WAIT_MS);
#else
    const struct timespec pause = {.tv_sec = 0, .tv_nsec = NVN_ASAGIRI_SHUTDOWN_WAIT_NS};
    const int result = nanosleep(&pause, NULL);
    (void)result;
#endif
}

static void asagiri_in_flight_add(AsagiriInFlight* entry) {
    pm_lock(&g_asagiri_in_flight_lock);
    entry->next = g_asagiri_in_flight;
    g_asagiri_in_flight = entry;
    pm_unlock(&g_asagiri_in_flight_lock);
}

/* Caller holds g_asagiri_in_flight_lock. */
static VkFence asagiri_in_flight_fence(uint64_t sync_token) {
    for (const AsagiriInFlight* entry = g_asagiri_in_flight; entry; entry = entry->next)
        if (entry->sync_token == sync_token) return entry->fence;
    return VK_NULL_HANDLE;
}

/* Caller holds g_asagiri_in_flight_lock. Removes the entry and frees it, returning its fence. */
static VkFence asagiri_in_flight_take(uint64_t sync_token) {
    AsagiriInFlight** link = &g_asagiri_in_flight;
    while (*link) {
        AsagiriInFlight* entry = *link;
        if (entry->sync_token == sync_token) {
            *link = entry->next;
            const VkFence fence = entry->fence;
            free(entry);
            return fence;
        }
        link = &entry->next;
    }
    return VK_NULL_HANDLE;
}

static void* asagiri_cb_memory_find(void* user_data, uint64_t address, uint64_t length) {
    (void)user_data;
    (void)address;
    (void)length;
    return NULL;
}

static bool asagiri_cb_object_find(void* user_data, uint64_t address, uint64_t generation,
                                   asagiri_object_desc* out_desc) {
    (void)user_data;
    (void)address;
    (void)generation;
    (void)out_desc;
    return false;
}

static asagiri_result asagiri_cb_shader_get(void* user_data, uint64_t program_address, uint64_t program_generation,
                                            uint32_t stage, asagiri_shader* out_shader) {
    (void)user_data;
    (void)program_address;
    (void)program_generation;
    (void)stage;
    (void)out_shader;
    return ASAGIRI_RESULT_UNSUPPORTED;
}

static void asagiri_cb_submission_done(void* user_data, uint64_t sync_token) {
    (void)user_data;
    pm_lock(&g_asagiri_in_flight_lock);
    const VkFence fence = asagiri_in_flight_take(sync_token);
    pm_unlock(&g_asagiri_in_flight_lock);
    if (fence == VK_NULL_HANDLE) {
        WARN("asagiri: submission_done for unknown sync token %llu\n", (unsigned long long)sync_token);
        return;
    }
    vkDestroyFence(g_vk.dev, fence, NULL);
}

static void asagiri_cb_frame_done(void* user_data, uint64_t frame_number) {
    (void)user_data;
    (void)frame_number;
}

static void asagiri_cb_effect_point(void* user_data, const char* point_name, asagiri_vulkan_handle command_buffer,
                                    const asagiri_target* targets, uint32_t target_count) {
    (void)user_data;
    (void)point_name;
    (void)command_buffer;
    (void)targets;
    (void)target_count;
}

static void asagiri_cb_log(void* user_data, asagiri_log_level level, const char* message) {
    (void)user_data;
    const char* name = "log";
    if (level == ASAGIRI_LOG_INFO) name = "info";
    else if (level == ASAGIRI_LOG_WARNING) name = "warning";
    else if (level == ASAGIRI_LOG_ERROR) name = "error";
    LOG("asagiri: %s: %s\n", name, message ? message : "(null)");
}

static void asagiri_cb_command_buffers_ready(void* user_data, uint64_t sync_token,
                                             const asagiri_vulkan_handle* command_buffers,
                                             uint32_t command_buffer_count) {
    (void)user_data;
    if (command_buffer_count && !command_buffers)
        fatal("vulkan: Asagiri's command_buffers_ready has a NULL array (count %u)", command_buffer_count);
    pm_lock(&g_asagiri_in_flight_lock);
    const VkFence fence = asagiri_in_flight_fence(sync_token);
    pm_unlock(&g_asagiri_in_flight_lock);
    if (fence == VK_NULL_HANDLE)
        fatal("vulkan: Asagiri's command_buffers_ready has no fence for sync token %llu",
              (unsigned long long)sync_token);
    VkCommandBuffer* cbs = NULL;
    if (command_buffer_count) {
        cbs = calloc(command_buffer_count, sizeof *cbs);
        if (!cbs) fatal("vulkan: out of memory for Asagiri's %u command buffers", command_buffer_count);
        for (uint32_t i = 0; i < command_buffer_count; i++)
            cbs[i] = (VkCommandBuffer)(uintptr_t)command_buffers[i];
    }
    const VkResult result = vk_submit_external_cbs(cbs, command_buffer_count, fence);
    free(cbs);
    if (result == VK_ERROR_DEVICE_LOST) fatal("vulkan: the GPU device was lost (driver reset or crash)");
    if (result != VK_SUCCESS) fatal("vulkan: Asagiri's command buffer submission failed (result %d)", (int)result);
}

int nvn_asagiri_start(void) {
    if (!g_nvn_asagiri_native) return 1;
    if (__atomic_load_n(&g_asagiri_shutting_down, __ATOMIC_SEQ_CST)) {
        WARN("asagiri: start refused: shutdown has begun\n");
        return 1;
    }
    if (g_asagiri_instance) return 1;
    if (!g_vk.dev || !g_vk.gfx) {
        WARN("asagiri: Vulkan device or graphics queue is missing, the renderer cannot start\n");
        return 0;
    }
    const asagiri_create_info info = {
        .size = sizeof(asagiri_create_info),
        .version = ASAGIRI_INTERFACE_VERSION,
        .device = (asagiri_vulkan_handle)(uintptr_t)g_vk.dev,
        .queue = (asagiri_vulkan_handle)(uintptr_t)g_vk.gfx,
        .queue_family_index = g_vk.gfx_family,
        .settings = {.size = sizeof(asagiri_settings), .version = ASAGIRI_INTERFACE_VERSION, .flags = 0},
        .callbacks =
            {
                .size = sizeof(asagiri_callbacks),
                .version = ASAGIRI_INTERFACE_VERSION,
                .memory_find = asagiri_cb_memory_find,
                .object_find = asagiri_cb_object_find,
                .shader_get = asagiri_cb_shader_get,
                .submission_done = asagiri_cb_submission_done,
                .frame_done = asagiri_cb_frame_done,
                .effect_point = asagiri_cb_effect_point,
                .log = asagiri_cb_log,
                .command_buffers_ready = asagiri_cb_command_buffers_ready,
            },
        .user_data = NULL,
    };
    asagiri* instance = NULL;
    const asagiri_result result = asagiri_create(&info, &instance);
    if (result != ASAGIRI_RESULT_OK) {
        g_asagiri_active = 0;
        WARN("asagiri: asagiri_create failed (result %d), the legacy Vulkan path stays\n", (int)result);
        return 1;
    }
    if (!instance) {
        g_asagiri_active = 0;
        WARN("asagiri: asagiri_create returned OK with a NULL instance, the legacy Vulkan path stays\n");
        return 1;
    }
    LOG("asagiri: instance created\n");
    g_asagiri_active = 1;
    g_asagiri_instance = instance;
    return 1;
}

void nvn_asagiri_shutdown(void) {
    __atomic_store_n(&g_asagiri_shutting_down, 1, __ATOMIC_SEQ_CST);
    int wait = 0;
    while (__atomic_load_n(&g_asagiri_active_submissions, __ATOMIC_SEQ_CST) != 0 &&
           wait < NVN_ASAGIRI_SHUTDOWN_WAIT_LIMIT) {
        asagiri_shutdown_wait_step();
        wait++;
    }
    const int active = __atomic_load_n(&g_asagiri_active_submissions, __ATOMIC_SEQ_CST);
    if (active != 0) {
        WARN("asagiri: shutdown timed out with %d active submissions, instance leaked\n", active);
        return;
    }
    asagiri* instance = g_asagiri_instance;
    if (!instance) {
        g_asagiri_active = 0;
        __atomic_store_n(&g_asagiri_shutting_down, 0, __ATOMIC_SEQ_CST);
        return;
    }
    const asagiri_result result = asagiri_destroy(instance);
    if (result != ASAGIRI_RESULT_OK)
        WARN("asagiri: asagiri_destroy failed (result %d)\n", (int)result);
    else
        LOG("asagiri: instance destroyed\n");
    g_asagiri_instance = NULL;
    g_asagiri_active = 0;
    __atomic_store_n(&g_asagiri_shutting_down, 0, __ATOMIC_SEQ_CST);
}

int nvn_asagiri_active(void) { return g_asagiri_active; }

int nvn_asagiri_fallen_back(void) {
    return __atomic_load_n(&g_asagiri_fallen_back, __ATOMIC_ACQUIRE) != 0;
}

static int asagiri_submit_frame(const uint64_t* handles, uint32_t count, int is_frame_last) {
    if (!g_asagiri_instance || !g_asagiri_active || nvn_asagiri_fallen_back()) return 0;
    if (count == 0) return 0;
    if (!handles) {
        WARN("asagiri: submit frame refused: no handles\n");
        return 0;
    }
    NvnAsagiriBuffer* buffers = calloc(count, sizeof *buffers);
    asagiri_command_list* cmd_lists = calloc(count, sizeof *cmd_lists);
    AsagiriInFlight* entry = calloc(1, sizeof *entry);
    if (!buffers || !cmd_lists || !entry) {
        WARN("asagiri: out of memory for %u frame handles\n", count);
        free(entry);
        free(cmd_lists);
        free(buffers);
        return 0;
    }
    VkFence fence = VK_NULL_HANDLE;
    const VkFenceCreateInfo fence_info = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    const VkResult fence_result = vkCreateFence(g_vk.dev, &fence_info, NULL, &fence);
    if (fence_result != VK_SUCCESS || fence == VK_NULL_HANDLE) {
        WARN("asagiri: vkCreateFence failed (result %d)\n", (int)fence_result);
        free(entry);
        free(cmd_lists);
        free(buffers);
        return 0;
    }
    NvnListStore* store = nvn_asagiri_lists_store();
    PMutex* lists_lock = nvn_asagiri_lists_lock();
    NvnAsagiriStats stats = {0};
    const NvnAsagiriSerializer serializer = {.store = store, .stats = &stats};
    int serialized = 1;
    for (uint32_t i = 0; i < count; i++) {
        pm_lock(lists_lock);
        const NvnOpList* list = nvn_list_find(store, handles[i]);
        const int ok = list && nvn_asagiri_serialize_list(&buffers[i], list, list->side, &serializer);
        pm_unlock(lists_lock);
        if (!list) {
            WARN("asagiri: serialize failed: frame handle %llx is not a live list\n", (unsigned long long)handles[i]);
            serialized = 0;
            break;
        }
        if (!ok || stats.budget_exhausted) {
            if (stats.budget_exhausted)
                WARN("asagiri: serialize failed for frame handle %llx: op budget exhausted\n",
                     (unsigned long long)handles[i]);
            else
                WARN("asagiri: serialize failed for frame handle %llx\n", (unsigned long long)handles[i]);
            serialized = 0;
            break;
        }
    }
    if (!serialized) {
        for (uint32_t i = 0; i < count; i++) nvn_asagiri_buffer_free(&buffers[i]);
        vkDestroyFence(g_vk.dev, fence, NULL);
        free(entry);
        free(cmd_lists);
        free(buffers);
        __atomic_store_n(&g_asagiri_fallen_back, 1, __ATOMIC_RELEASE);
        return 0;
    }
    for (uint32_t i = 0; i < count; i++) {
        cmd_lists[i].size = sizeof(asagiri_command_list);
        cmd_lists[i].version = ASAGIRI_INTERFACE_VERSION;
        cmd_lists[i].data = buffers[i].data;
        cmd_lists[i].length = buffers[i].used;
    }
    const uint64_t sync_token = ++g_asagiri_sync_token;
    const uint64_t frame_number = ++g_asagiri_frame_number;
    entry->sync_token = sync_token;
    entry->fence = fence;
    asagiri_in_flight_add(entry);
    const asagiri_submission submission = {
        .size = sizeof(asagiri_submission),
        .version = ASAGIRI_INTERFACE_VERSION,
        .command_lists = cmd_lists,
        .command_list_count = count,
        .sync_token = sync_token,
        .wait_semaphores = NULL,
        .wait_semaphore_count = 0,
        .signal_semaphores = NULL,
        .signal_semaphore_count = 0,
        .targets = NULL,
        .target_count = 0,
        .frame_number = frame_number,
        .completion_fence = (asagiri_vulkan_handle)(uintptr_t)fence,
        .is_frame_last = is_frame_last ? 1u : 0u,
    };
    const char* reason = NULL;
    const asagiri_result result = asagiri_submission_submit(g_asagiri_instance, &submission, &reason);
    for (uint32_t i = 0; i < count; i++) nvn_asagiri_buffer_free(&buffers[i]);
    free(cmd_lists);
    free(buffers);
    if (result == ASAGIRI_RESULT_OK) return 1;
    if (result == ASAGIRI_RESULT_UNSUPPORTED) {
        WARN("asagiri: submission unsupported: %s\n", reason ? reason : "(no reason)");
        __atomic_store_n(&g_asagiri_fallen_back, 1, __ATOMIC_RELEASE);
    } else {
        WARN("asagiri: submission failed (result %d): %s\n", (int)result, reason ? reason : "(no reason)");
    }
    pm_lock(&g_asagiri_in_flight_lock);
    const VkFence failed_fence = asagiri_in_flight_take(sync_token);
    pm_unlock(&g_asagiri_in_flight_lock);
    if (failed_fence != VK_NULL_HANDLE) vkDestroyFence(g_vk.dev, failed_fence, NULL);
    return 0;
}

int nvn_asagiri_submit_frame(const uint64_t* handles, uint32_t count, int is_frame_last) {
    if (__atomic_load_n(&g_asagiri_shutting_down, __ATOMIC_SEQ_CST)) return 0;
    __atomic_add_fetch(&g_asagiri_active_submissions, 1, __ATOMIC_SEQ_CST);
    /* The second load closes the race with shutdown's store: seq_cst orders the flag and the counter. */
    if (__atomic_load_n(&g_asagiri_shutting_down, __ATOMIC_SEQ_CST)) {
        __atomic_sub_fetch(&g_asagiri_active_submissions, 1, __ATOMIC_SEQ_CST);
        return 0;
    }
    const int submitted = asagiri_submit_frame(handles, count, is_frame_last);
    __atomic_sub_fetch(&g_asagiri_active_submissions, 1, __ATOMIC_SEQ_CST);
    return submitted;
}
#else
int nvn_asagiri_start(void) { return 1; }
void nvn_asagiri_shutdown(void) {}
int nvn_asagiri_active(void) { return 0; }
int nvn_asagiri_submit_frame(const uint64_t* handles, uint32_t count, int is_frame_last) {
    (void)handles;
    (void)count;
    (void)is_frame_last;
    return 0;
}
int nvn_asagiri_fallen_back(void) { return 0; }
#endif
