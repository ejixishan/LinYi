#include "../src/key_state_machine.h"

#include <stdio.h>
#include <stdlib.h>

static int failures = 0;
static int checks = 0;

#define CHECK(condition)                                                        \
    do {                                                                        \
        ++checks;                                                               \
        if (!(condition)) {                                                     \
            ++failures;                                                         \
            fprintf(stderr, "FAIL %s:%d: %s\n", __func__, __LINE__,          \
                    #condition);                                                \
        }                                                                       \
    } while (0)

static VmcKeyState make_up_key(void) {
    VmcKeyState state;
    vmc_key_init(&state, VMC_ACTION_VOLUME_UP, VMC_ACTION_MEDIA_NEXT, 500, 300);
    return state;
}

static VmcKeyState make_down_key(void) {
    VmcKeyState state;
    vmc_key_init(&state, VMC_ACTION_VOLUME_DOWN, VMC_ACTION_MEDIA_PREVIOUS,
                 500, 300);
    return state;
}

static void test_short_up_and_down(void) {
    VmcKeyState up = make_up_key();
    VmcKeyState down = make_down_key();
    CHECK(vmc_key_down(&up, 1000).accepted);
    CHECK(vmc_key_poll(&up, 1499).action == VMC_ACTION_NONE);
    CHECK(vmc_key_up(&up, 1499).action == VMC_ACTION_VOLUME_UP);
    CHECK(vmc_key_down(&down, 2000).accepted);
    CHECK(vmc_key_up(&down, 2100).action == VMC_ACTION_VOLUME_DOWN);
}

static void test_long_up_and_down(void) {
    VmcKeyState up = make_up_key();
    VmcKeyState down = make_down_key();
    vmc_key_down(&up, 0);
    CHECK(vmc_key_poll(&up, 499).action == VMC_ACTION_NONE);
    CHECK(vmc_key_poll(&up, 500).action == VMC_ACTION_MEDIA_NEXT);
    CHECK(vmc_key_poll(&up, 900).action == VMC_ACTION_NONE);
    CHECK(vmc_key_up(&up, 900).action == VMC_ACTION_NONE);

    vmc_key_down(&down, 1000);
    CHECK(vmc_key_poll(&down, 1500).action == VMC_ACTION_MEDIA_PREVIOUS);
    CHECK(vmc_key_up(&down, 1600).action == VMC_ACTION_NONE);
}

static void test_exact_release_boundary(void) {
    VmcKeyState state = make_up_key();
    vmc_key_down(&state, 100);
    CHECK(vmc_key_up(&state, 599).action == VMC_ACTION_VOLUME_UP);
    vmc_key_down(&state, 1000);
    CHECK(vmc_key_up(&state, 1500).action == VMC_ACTION_MEDIA_NEXT);
}

static void test_duplicate_down_does_not_extend_press(void) {
    VmcKeyState state = make_up_key();
    vmc_key_down(&state, 0);
    CHECK(!vmc_key_down(&state, 200).accepted);
    CHECK(vmc_key_deadline(&state) == 500);
    CHECK(vmc_key_poll(&state, 500).action == VMC_ACTION_MEDIA_NEXT);
}

static void test_double_tap_inclusive_boundary(void) {
    VmcKeyState state = make_up_key();
    VmcResult result;
    vmc_key_down(&state, 0);
    CHECK(vmc_key_up(&state, 100).action == VMC_ACTION_VOLUME_UP);
    result = vmc_key_down(&state, 400);
    CHECK(result.double_tap_candidate);
    CHECK(result.action == VMC_ACTION_NONE);
    CHECK(vmc_key_up(&state, 450).action == VMC_ACTION_VOLUME_UP);
}

static void test_outside_double_tap_window(void) {
    VmcKeyState state = make_up_key();
    vmc_key_down(&state, 0);
    vmc_key_up(&state, 100);
    CHECK(!vmc_key_down(&state, 401).double_tap_candidate);
    CHECK(vmc_key_up(&state, 450).action == VMC_ACTION_VOLUME_UP);
}

static void test_second_press_can_be_long(void) {
    VmcKeyState state = make_down_key();
    vmc_key_down(&state, 0);
    CHECK(vmc_key_up(&state, 80).action == VMC_ACTION_VOLUME_DOWN);
    CHECK(vmc_key_down(&state, 200).double_tap_candidate);
    CHECK(vmc_key_poll(&state, 700).action == VMC_ACTION_MEDIA_PREVIOUS);
    CHECK(vmc_key_up(&state, 800).action == VMC_ACTION_NONE);
}

static void test_long_press_breaks_double_sequence(void) {
    VmcKeyState state = make_up_key();
    vmc_key_down(&state, 0);
    vmc_key_poll(&state, 500);
    vmc_key_up(&state, 600);
    CHECK(!vmc_key_down(&state, 700).double_tap_candidate);
    CHECK(vmc_key_up(&state, 750).action == VMC_ACTION_VOLUME_UP);
}

static void test_spurious_release_is_ignored(void) {
    VmcKeyState state = make_up_key();
    CHECK(!vmc_key_up(&state, 100).accepted);
    CHECK(vmc_key_deadline(&state) == -1);
}

static void test_reset_cancels_all_pending_actions(void) {
    VmcKeyState state = make_up_key();
    vmc_key_down(&state, 0);
    vmc_key_reset(&state);
    CHECK(vmc_key_deadline(&state) == -1);
    CHECK(vmc_key_poll(&state, 1000).action == VMC_ACTION_NONE);
    CHECK(vmc_key_up(&state, 1000).action == VMC_ACTION_NONE);
    CHECK(!vmc_key_down(&state, 1100).double_tap_candidate);
}

static void test_deadline_disappears_after_long_action(void) {
    VmcKeyState state = make_up_key();
    vmc_key_down(&state, 10);
    CHECK(vmc_key_deadline(&state) == 510);
    vmc_key_poll(&state, 510);
    CHECK(vmc_key_deadline(&state) == -1);
}

int main(void) {
    test_short_up_and_down();
    test_long_up_and_down();
    test_exact_release_boundary();
    test_duplicate_down_does_not_extend_press();
    test_double_tap_inclusive_boundary();
    test_outside_double_tap_window();
    test_second_press_can_be_long();
    test_long_press_breaks_double_sequence();
    test_spurious_release_is_ignored();
    test_reset_cancels_all_pending_actions();
    test_deadline_disappears_after_long_action();

    if (failures != 0) {
        fprintf(stderr, "%d of %d checks failed\n", failures, checks);
        return EXIT_FAILURE;
    }
    printf("All %d state-machine checks passed.\n", checks);
    return EXIT_SUCCESS;
}
