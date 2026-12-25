/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* The Asagiri renderer instance: created at the end of vkr_start and destroyed at exit. The callbacks are stubs for
   Unit 2; real implementations come in Units 3-6. */
#include "nx/gpu/nvn/nvn_asagiri.h"

#if defined(SNX_HAVE_ASAGIRI) && SNX_HAVE_ASAGIRI
#include <asagiri/asagiri.h>
#include "nx/gpu/vk/vk.h"
#include "nx/runtime/platform/log.h"

extern int g_nvn_asagiri_native; /* defined in nvn_cmdlist.c, set from SNX_ARCEUS_ASAGIRI_NATIVE */

static asagiri* g_asagiri_instance;
static int g_asagiri_active;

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
    (void)sync_token;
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
    (void)sync_token;
    (void)command_buffers;
    (void)command_buffer_count;
}

int nvn_asagiri_start(void) {
    if (!g_nvn_asagiri_native) return 1;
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
    asagiri* instance = g_asagiri_instance;
    if (!instance) {
        g_asagiri_active = 0;
        return;
    }
    const asagiri_result result = asagiri_destroy(instance);
    if (result != ASAGIRI_RESULT_OK)
        WARN("asagiri: asagiri_destroy failed (result %d)\n", (int)result);
    else
        LOG("asagiri: instance destroyed\n");
    g_asagiri_instance = NULL;
    g_asagiri_active = 0;
}

int nvn_asagiri_active(void) { return g_asagiri_active; }
#else
int nvn_asagiri_start(void) { return 1; }
void nvn_asagiri_shutdown(void) {}
int nvn_asagiri_active(void) { return 0; }
#endif
