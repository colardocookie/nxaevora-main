/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* A second translation unit of the graphics rows' switches (arceus_graphics.h). */
#include "nx/runtime/arceus_graphics.h"

void arceus_graphics_unit_query(void);

/* Queries the disabled Ultra Performance row from this unit: its line shares the run's count with the test's. */
void arceus_graphics_unit_query(void) {
    g_settings.upscaler = ARCEUS_UPSCALER_OFF;
    g_settings.upscaling_quality = ARCEUS_UPSCALING_QUALITY_ULTRA_PERFORMANCE;
    g_settings.anti_aliasing = ARCEUS_ANTI_ALIASING_OFF;
    arceus_graphics("SNX_ARCEUS_SCENE_SCALE");
}
