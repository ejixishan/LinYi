#include "../src/screen_state.h"

#include <stdio.h>
#include <stdlib.h>

static int failures = 0;
static int checks = 0;

#define CHECK_OFF(expected, dump)                                               \
    do {                                                                        \
        ++checks;                                                               \
        if (vmc_screen_off_from_power_dump(dump) != (expected)) {               \
            ++failures;                                                         \
            fprintf(stderr, "FAIL %s:%d: expected %d\n", __func__, __LINE__,  \
                    (expected));                                                \
        }                                                                       \
    } while (0)

int main(void) {
    CHECK_OFF(1, "Power Manager State:\n  mWakefulness=Asleep\n");
    CHECK_OFF(1, "  mWakefulness=Dozing\n");
    CHECK_OFF(0, "  mWakefulness=Awake\n  mInteractive=true\n");
    CHECK_OFF(0, "  mWakefulness=Dreaming\n");
    CHECK_OFF(1, "Display Power: state=OFF\n");
    CHECK_OFF(0, "Display Power: state=ON\n");
    CHECK_OFF(1, "  mInteractive=false\n");
    CHECK_OFF(0, "  mInteractive=true\n");
    CHECK_OFF(0, "unrecognized output\n");
    CHECK_OFF(0, NULL);

    if (failures != 0) {
        fprintf(stderr, "%d of %d screen-state checks failed\n", failures,
                checks);
        return EXIT_FAILURE;
    }
    printf("All %d screen-state checks passed.\n", checks);
    return EXIT_SUCCESS;
}
