#ifndef VMC_KEY_STATE_MACHINE_H
#define VMC_KEY_STATE_MACHINE_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    VMC_ACTION_NONE = 0,
    VMC_ACTION_VOLUME_UP,
    VMC_ACTION_VOLUME_DOWN,
    VMC_ACTION_MEDIA_NEXT,
    VMC_ACTION_MEDIA_PREVIOUS
} VmcAction;

typedef struct {
    VmcAction action;
    bool accepted;
    bool double_tap_candidate;
} VmcResult;

typedef struct {
    bool pressed;
    bool long_fired;
    bool last_release_valid;
    int64_t down_ms;
    int64_t last_release_ms;
    int64_t long_press_ms;
    int64_t double_tap_ms;
    VmcAction short_action;
    VmcAction long_action;
} VmcKeyState;

void vmc_key_init(VmcKeyState *state, VmcAction short_action,
                  VmcAction long_action, int64_t long_press_ms,
                  int64_t double_tap_ms);
VmcResult vmc_key_down(VmcKeyState *state, int64_t now_ms);
VmcResult vmc_key_up(VmcKeyState *state, int64_t now_ms);
VmcResult vmc_key_poll(VmcKeyState *state, int64_t now_ms);
int64_t vmc_key_deadline(const VmcKeyState *state);
void vmc_key_reset(VmcKeyState *state);

#endif
