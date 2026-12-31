/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* The Asagiri renderer instance (gpu/nvn/nvn_asagiri.c): created at the end of the Vulkan renderer start, destroyed by
   the renderer's shutdown callback, and the engine side of the frame submission path. */
#ifndef SNX_NVN_ASAGIRI_H
#define SNX_NVN_ASAGIRI_H
#include "common/filesystem/host.h"
#include "nx/gpu/nvn/nvn_cmdlist.h"
#include "nx/gpu/nvn/nvn_objtab.h"

/* Creates the Asagiri instance when Asagiri is built and g_nvn_asagiri_native is not 0. Returns 1 on success, when
   Asagiri is not active, during shutdown, or when asagiri_create fails (the legacy Vulkan path continues); returns 0
   when the Vulkan device or graphics queue is missing and the renderer cannot start. */
int nvn_asagiri_start(void);
/* Closes submission admission, waits for active submissions, destroys the instance when there is one, then clears it
   and the active flag. On wait timeout it logs a warning, leaks the instance and keeps admission closed. */
void nvn_asagiri_shutdown(void);
/* 1 when the Asagiri instance was created successfully, else 0. */
int nvn_asagiri_active(void);
/* Submits the frame's listed handles to Asagiri when the instance is active and not fallen back. present_texture and
   present_generation are the present target's texture address and generation, emitted as the first serialized op.
   Returns 1 when Asagiri accepted the submission (the caller skips the legacy replay), 0 when the caller runs the
   legacy replay. */
int nvn_asagiri_submit_frame(const uint64_t* handles, uint32_t count, int is_frame_last, uint64_t present_texture,
                             uint32_t present_generation);
/* 1 when an Asagiri submission was refused or its serialization failed and the legacy path stays on, else 0. */
int nvn_asagiri_fallen_back(void);
/* The canonical name of the "present" target in the Asagiri v4 interface (a local constant until the lib header
   has it). */
#define NVN_ASAGIRI_PRESENT_TARGET_NAME "present"
/* The Asagiri target and effect point names of Unit 6 b1: local constants until the lib header has them. */
#define NVN_ASAGIRI_TARGET_SCENE_COLOR "scene_color"
#define NVN_ASAGIRI_TARGET_SCENE_DEPTH "scene_depth"
#define NVN_ASAGIRI_TARGET_GBUFFER_NORMAL "gbuffer_normal"
#define NVN_ASAGIRI_EFFECT_POINT_PRE_LIT_AO "pre_lit_ao"
#define NVN_ASAGIRI_EFFECT_POINT_POST_LIT_AO "post_lit_ao"
/* One Asagiri target borrowed by the engine from nvn_asagiri_target_acquire until nvn_asagiri_target_release. */
typedef struct {
    const char* name;
    uint64_t image;
    uint64_t semaphore;
    uint32_t layout;
    uint32_t width;
    uint32_t height;
} NvnAsagiriTarget;
/* Acquires the named target from Asagiri when active and not fallen back. Returns 1 when target is filled, else 0
   (the bridge is inactive, the target is unsupported, or the call failed; then no release is needed). Holds no
   engine lock at the Asagiri call. */
int nvn_asagiri_target_acquire(const char* name, NvnAsagiriTarget* target);
/* Returns target to Asagiri with target->layout as its final layout. Does nothing when the bridge is inactive or
   fallen back. Logs a warning when Asagiri refuses. Holds no engine lock at the Asagiri call. */
void nvn_asagiri_target_release(NvnAsagiriTarget* target);
/* The GPU-thread present path for the frame of the last accepted submission: waits for its frame_done, acquires the
   "present" target, presents it with vk_present_external_image using crop (NULL shows the whole image) and releases
   the target. Returns 1 when it presented, 0 when the frame did not complete or the target was not acquired (the
   caller runs the legacy present). */
int nvn_asagiri_present_frame(const int32_t crop[4]);
/* The live list store of nvn_native.c and its lock: the Asagiri submission path reads them on the GPU thread. */
NvnListStore* nvn_asagiri_lists_store(void);
PMutex* nvn_asagiri_lists_lock(void);
/* The live object table of nvn_native.c and its lock: object_find reads the object records under the lock. */
NvnObjTab* nvn_asagiri_objtab(void);
PMutex* nvn_asagiri_objs_lock(void);
/* Drops the cached SPIR-V and binding layout of one program; the object removal path calls this. */
void nvn_asagiri_shader_cache_remove(uint64_t program_address);
/* Reports a new generation of one NVN object to Asagiri when it is active. Internal NVN kinds are ignored; a refusal
   logs one warning and changes nothing. */
void nvn_asagiri_object_changed(NvnObjKind nvn_kind, uint64_t address, uint32_t generation);
/* Reports the removal of one NVN object to Asagiri when it is active. A removed program drops its cached shaders
   after the report; internal NVN kinds are ignored; a refusal logs one warning and changes nothing. */
void nvn_asagiri_object_removed(NvnObjKind nvn_kind, uint64_t address, uint32_t generation);
/* Reports that the guest CPU is about to read or write [address, address + length) to Asagiri when the bridge is
   active and not fallen back. A zero address or length is ignored; a refusal logs and changes nothing. */
void nvn_asagiri_range_need_read(uint64_t address, uint64_t length);
void nvn_asagiri_range_need_write(uint64_t address, uint64_t length);
/* Reports a guest CPU span to Asagiri once for each GPU alias of the span, after gmmu_aliases returns. */
void nvn_asagiri_range_need_read_cpu(uint64_t cpu_address, uint64_t length);
void nvn_asagiri_range_need_write_cpu(uint64_t cpu_address, uint64_t length);
/* Reports the all-range sentinel (0, UINT64_MAX) to Asagiri: read flushes all GPU writes, write clears all ranges. */
void nvn_asagiri_range_need_read_all(void);
void nvn_asagiri_range_need_write_all(void);
/* Defers range write reports made while vk_lock() is held on this thread until the outermost vk_unlock() flushes
   them. Zero address or length is ignored. The fixed-capacity thread-local queue allocates no heap; overflow
   collapses to the all-range write report. */
void nvn_asagiri_range_defer_write(uint64_t address, uint64_t length);
void nvn_asagiri_range_defer_write_cpu(uint64_t cpu_address, uint64_t length);
void nvn_asagiri_range_defer_write_all(void);
/* Sends this thread's deferred write ranges in order after clearing the queue; skips inactive, fallen-back and
   shutting-down states. */
void nvn_asagiri_range_flush_deferred(void);

#endif
