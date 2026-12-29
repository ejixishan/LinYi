#include "key_state_machine.h"

#include <stddef.h>

static VmcResult result_make(VmcAction action, bool accepted) {
    VmcResult result;
    result.action = action;
    result.accepted = accepted;
    result.double_tap_candidate = false;
    return result;
}

void vmc_key_init(VmcKeyState *state, VmcAction short_action,
                  VmcAction long_action, int64_t long_press_ms,
                  int64_t double_tap_ms) {
    if (state == NULL) {
        return;
    }
    state->pressed = false;
    state->long_fired = false;
    state->last_release_valid = false;
    state->down_ms = 0;
    state->last_release_ms = 0;
    state->long_press_ms = long_press_ms;
    state->double_tap_ms = double_tap_ms;
    state->short_action = short_action;
    state->long_action = long_action;
}

VmcResult vmc_key_down(VmcKeyState *state, int64_t now_ms) {
    VmcResult result = result_make(VMC_ACTION_NONE, false);
    if (state == NULL || state->pressed) {
        /* A duplicate down or EV_KEY repeat must not restart the timer. */
        return result;
    }

    result.accepted = true;
    if (state->last_release_valid && now_ms >= state->last_release_ms &&
        now_ms - state->last_release_ms <= state->double_tap_ms) {
        result.double_tap_candidate = true;
    }

    state->pressed = true;
    state->long_fired = false;
    state->down_ms = now_ms;
    return result;
}

VmcResult vmc_key_poll(VmcKeyState *state, int64_t now_ms) {
    VmcResult result = result_make(VMC_ACTION_NONE, false);
    if (state == NULL || !state->pressed || state->long_fired ||
        now_ms < state->down_ms ||
        now_ms - state->down_ms < state->long_press_ms) {
        return result;
    }

    state->long_fired = true;
    state->last_release_valid = false;
    result.action = state->long_action;
    result.accepted = true;
    return result;
}

VmcResult vmc_key_up(VmcKeyState *state, int64_t now_ms) {
    VmcResult result = result_make(VMC_ACTION_NONE, false);
    if (state == NULL || !state->pressed) {
        return result;
    }

    state->pressed = false;
    result.accepted = true;

    if (state->long_fired) {
        /* The media action already fired; a long-press release is silent. */
        state->last_release_valid = false;
        return result;
    }

    if (now_ms >= state->down_ms &&
        now_ms - state->down_ms >= state->long_press_ms) {
        /* Exactly at the boundary is long, even if poll lost the race. */
        state->long_fired = true;
        state->last_release_valid = false;
        result.action = state->long_action;
        return result;
    }

    state->last_release_ms = now_ms;
    state->last_release_valid = true;
    result.action = state->short_action;
    return result;
}

int64_t vmc_key_deadline(const VmcKeyState *state) {
    if (state == NULL || !state->pressed || state->long_fired) {
        return -1;
    }
    return state->down_ms + state->long_press_ms;
}

void vmc_key_reset(VmcKeyState *state) {
    if (state == NULL) {
        return;
    }
    state->pressed = false;
    state->long_fired = false;
    state->last_release_valid = false;
    state->down_ms = 0;
    state->last_release_ms = 0;
}
