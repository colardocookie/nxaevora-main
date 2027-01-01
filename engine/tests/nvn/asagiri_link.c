/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* The Asagiri renderer's C interface is reachable from the engine's C test: the header compiles, the interface
   version matches, a NULL instance is refused, and the settings and callbacks types are complete. */
#include <stdio.h>

#if defined(SNX_HAVE_ASAGIRI) && SNX_HAVE_ASAGIRI
#include <asagiri/asagiri.h>

static int failures;
#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
            failures++;                                                      \
        }                                                                    \
    } while (0)

int main(void) {
    CHECK(ASAGIRI_INTERFACE_VERSION == 4u || ASAGIRI_INTERFACE_VERSION == 5u || ASAGIRI_INTERFACE_VERSION == 6u);
#if ASAGIRI_INTERFACE_VERSION >= 5u
    CHECK(sizeof(((const asagiri_create_info*)0)->device_memory_type_index) > 0u);
    CHECK(sizeof(((const asagiri_submission*)0)->host_buffer_count) > 0u);
    CHECK(sizeof(((const asagiri_submission*)0)->host_buffers) > 0u);
#endif
    CHECK(asagiri_destroy(NULL) == ASAGIRI_RESULT_INVALID_ARGUMENT);
    CHECK(sizeof(asagiri_settings) > 0u);
    CHECK(sizeof(asagiri_callbacks) > 0u);
    CHECK(sizeof(((const asagiri_create_info*)0)->host_memory_type_index) > 0u);
    CHECK(sizeof(((const asagiri_create_info*)0)->host_memory_coherent) > 0u);
    CHECK(sizeof(((const asagiri_callbacks*)0)->memory_find_run) > 0u);
    CHECK(sizeof(((const asagiri_callbacks*)0)->submit_readback) > 0u);
    CHECK(sizeof(((const asagiri_callbacks*)0)->range_gpu_written) > 0u);
    if (failures) {
        printf("%d failures\n", failures);
        return 1;
    }
    printf("asagiri_link: ok\n");
    return 0;
}
#else
int main(void) {
    printf("asagiri_link: SNX_HAVE_ASAGIRI is not set\n");
    return 0;
}
#endif
