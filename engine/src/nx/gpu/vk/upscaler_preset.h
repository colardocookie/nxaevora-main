/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#ifndef SNX_VK_UPSCALER_PRESET_H
#define SNX_VK_UPSCALER_PRESET_H
/* The values of SnxUpscalerCreate.render_preset (upscaler.h). Pure: no Vulkan header, so that the settings
   rows and their test include it. A value outside these is the module's own default. */
enum {
    SNX_UPSCALER_PRESET_DEFAULT = 0,
    SNX_UPSCALER_PRESET_K = 1,
    SNX_UPSCALER_PRESET_M = 2,
    SNX_UPSCALER_PRESET_L = 3
};
#endif
