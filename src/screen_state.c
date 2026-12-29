#include "screen_state.h"

#include <stddef.h>
#include <string.h>

int vmc_screen_off_from_power_dump(const char *dump) {
    if (dump == NULL) {
        return 0;
    }
    if (strstr(dump, "mWakefulness=Asleep") != NULL ||
        strstr(dump, "mWakefulness=Dozing") != NULL) {
        return 1;
    }
    if (strstr(dump, "mWakefulness=Awake") != NULL ||
        strstr(dump, "mWakefulness=Dreaming") != NULL) {
        return 0;
    }
    if (strstr(dump, "Display Power: state=OFF") != NULL) {
        return 1;
    }
    if (strstr(dump, "Display Power: state=ON") != NULL) {
        return 0;
    }
    if (strstr(dump, "mInteractive=false") != NULL) {
        return 1;
    }
    /* Unknown or inaccessible power state must never take over keys. */
    return 0;
}
