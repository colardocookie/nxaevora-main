/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* The Asagiri renderer instance (gpu/nvn/nvn_asagiri.c): created at the end of the Vulkan renderer start and
   destroyed by the renderer's shutdown callback. */
#ifndef SNX_NVN_ASAGIRI_H
#define SNX_NVN_ASAGIRI_H

/* Creates the Asagiri instance when Asagiri is built and g_nvn_asagiri_native is not 0. Returns 1 on success, when
   Asagiri is not active, or when asagiri_create fails (the legacy Vulkan path continues); returns 0 when the Vulkan
   device or graphics queue is missing and the renderer cannot start. */
int nvn_asagiri_start(void);
/* Destroys the instance when there is one, then clears it and the active flag. */
void nvn_asagiri_shutdown(void);
/* 1 when the Asagiri instance was created successfully, else 0. */
int nvn_asagiri_active(void);

#endif
