/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
#include "nx/gpu/vk/submit_us.h"
#include <stdio.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d failed: %s\n", __LINE__, #x); return 1; } } while (0)

int main(void) {
    const struct {
        const char* value;
        uint64_t ns;
    } valid[] = {{NULL, 1000000}, {"0", 1000000}, {"1000", 1000000}, {"100", 100000},
                 {"101", 101000}, {"12000", 12000000}, {"99999", 99999000}, {"100000", 100000000}};
    const char* invalid[] = {"", "1", "99", "100001", "-100", "+100", " 100", "100 ", "100\n", "0x100",
                             "1e3", "100.0", "0x", "4294967396", "18446744073709551716"};
    for (unsigned i = 0; i < sizeof valid / sizeof *valid; i++) {
        int bad = -1;
        CHECK(vk_submit_us_parse(valid[i].value, &bad) == valid[i].ns);
        CHECK(!bad);
        CHECK(vk_submit_us_parse(valid[i].value, NULL) == valid[i].ns);
    }
    for (unsigned i = 0; i < sizeof invalid / sizeof *invalid; i++) {
        int bad = -1;
        CHECK(vk_submit_us_parse(invalid[i], &bad) == 1000000);
        CHECK(bad == 1);
        CHECK(vk_submit_us_parse(invalid[i], NULL) == 1000000);
    }
    return 0;
}
