#ifndef VMC_SCREEN_STATE_H
#define VMC_SCREEN_STATE_H

/* 1 = screen off/dozing, 0 = screen on or unknown (safe pass-through). */
int vmc_screen_off_from_power_dump(const char *dump);

#endif
