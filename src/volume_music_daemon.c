#define _GNU_SOURCE
#include "key_state_machine.h"
#include "screen_state.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/input.h>
#include <linux/uinput.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#ifndef O_CLOEXEC
#define O_CLOEXEC 0
#endif

#define VMC_MAX_DEVICES 24
#define VMC_VIRTUAL_VENDOR 0x4b53
#define VMC_VIRTUAL_PRODUCT 0x564d
#define VMC_DEFAULT_LONG_MS 500
#define VMC_DEFAULT_DOUBLE_MS 300
#define VMC_DEFAULT_SCREEN_POLL_MS 300
#define VMC_RESCAN_MS 5000
#define VMC_ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define VMC_BITS_PER_LONG ((unsigned int)(8 * sizeof(unsigned long)))
#define VMC_NBITS(max) ((unsigned int)(max) / VMC_BITS_PER_LONG + 1)

typedef struct {
    int long_press_ms;
    int double_tap_ms;
    int screen_poll_ms;
} VmcConfig;

typedef struct {
    char path[PATH_MAX];
    char name[UINPUT_MAX_NAME_SIZE];
    int fd;
    int virtual_fd;
    bool grabbed;
    unsigned long key_bits[VMC_NBITS(KEY_MAX)];
} VmcDevice;

typedef struct {
    VmcKeyState state;
    int device_index;
} VmcRuntimeKey;

static VmcDevice g_devices[VMC_MAX_DEVICES];
static VmcRuntimeKey g_keys[2];
static VmcConfig g_config = {
    VMC_DEFAULT_LONG_MS,
    VMC_DEFAULT_DOUBLE_MS,
    VMC_DEFAULT_SCREEN_POLL_MS
};
static volatile sig_atomic_t g_running = 1;
static bool g_screen_off = false;

static bool bit_test(const unsigned long *bits, unsigned int bit) {
    return (bits[bit / VMC_BITS_PER_LONG] &
            (1UL << (bit % VMC_BITS_PER_LONG))) != 0;
}

static int64_t monotonic_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0;
    }
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void on_signal(int signal_number) {
    (void)signal_number;
    g_running = 0;
}

static char *trim(char *text) {
    char *end;
    while (*text == ' ' || *text == '\t' || *text == '\r' || *text == '\n') {
        ++text;
    }
    end = text + strlen(text);
    while (end > text &&
           (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r' ||
            end[-1] == '\n')) {
        --end;
    }
    *end = '\0';
    return text;
}

static void config_value(const char *key, int value) {
    int *target = NULL;
    int minimum = 0;
    int maximum = 0;

    if (strcmp(key, "LONG_PRESS_MS") == 0) {
        target = &g_config.long_press_ms;
        minimum = 200;
        maximum = 2000;
    } else if (strcmp(key, "DOUBLE_TAP_MS") == 0) {
        target = &g_config.double_tap_ms;
        minimum = 100;
        maximum = 1000;
    } else if (strcmp(key, "SCREEN_POLL_MS") == 0) {
        target = &g_config.screen_poll_ms;
        minimum = 100;
        maximum = 5000;
    }

    if (target == NULL) {
        return;
    }
    if (value < minimum || value > maximum) {
        fprintf(stderr, "Ignoring %s=%d; allowed range is %d..%d\n", key,
                value, minimum, maximum);
        return;
    }
    *target = value;
}

static void load_config(const char *path) {
    FILE *file = fopen(path, "r");
    char line[256];
    if (file == NULL) {
        fprintf(stderr, "Cannot read %s (%s); using defaults\n", path,
                strerror(errno));
        return;
    }

    while (fgets(line, sizeof(line), file) != NULL) {
        char *comment = strchr(line, '#');
        char *equals;
        char *key;
        char *value;
        char *end = NULL;
        long parsed;
        if (comment != NULL) {
            *comment = '\0';
        }
        equals = strchr(line, '=');
        if (equals == NULL) {
            continue;
        }
        *equals = '\0';
        key = trim(line);
        value = trim(equals + 1);
        if (*key == '\0' || *value == '\0') {
            continue;
        }
        errno = 0;
        parsed = strtol(value, &end, 10);
        if (errno != 0 || end == value || *trim(end) != '\0' ||
            parsed < INT_MIN || parsed > INT_MAX) {
            fprintf(stderr, "Ignoring invalid numeric setting: %s=%s\n", key,
                    value);
            continue;
        }
        config_value(key, (int)parsed);
    }
    fclose(file);
}

/* Returns 1 for off/dozing, 0 for on/unknown. Unknown fails open to Android. */
static int query_screen_off(void) {
    int pipe_fds[2];
    pid_t pid;
    char output[32768];
    size_t used = 0;
    int status = 0;

    if (pipe(pipe_fds) != 0) {
        return 0;
    }
    pid = fork();
    if (pid < 0) {
        close(pipe_fds[0]);
        close(pipe_fds[1]);
        return 0;
    }
    if (pid == 0) {
        int null_fd;
        close(pipe_fds[0]);
        dup2(pipe_fds[1], STDOUT_FILENO);
        close(pipe_fds[1]);
        null_fd = open("/dev/null", O_WRONLY | O_CLOEXEC);
        if (null_fd >= 0) {
            dup2(null_fd, STDERR_FILENO);
            close(null_fd);
        }
        execl("/system/bin/dumpsys", "dumpsys", "power", (char *)NULL);
        _exit(127);
    }

    close(pipe_fds[1]);
    for (;;) {
        ssize_t count;
        if (used < sizeof(output) - 1) {
            count = read(pipe_fds[0], output + used,
                         sizeof(output) - 1 - used);
        } else {
            char discard[1024];
            count = read(pipe_fds[0], discard, sizeof(discard));
        }
        if (count > 0) {
            if (used < sizeof(output) - 1) {
                used += (size_t)count;
                if (used > sizeof(output) - 1) {
                    used = sizeof(output) - 1;
                }
            }
            continue;
        }
        if (count < 0 && errno == EINTR) {
            continue;
        }
        break;
    }
    close(pipe_fds[0]);
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
    }
    output[used] = '\0';

    return vmc_screen_off_from_power_dump(output);
}

static int write_all(int fd, const void *data, size_t size) {
    const unsigned char *cursor = (const unsigned char *)data;
    size_t remaining = size;
    while (remaining > 0) {
        ssize_t written = write(fd, cursor, remaining);
        if (written > 0) {
            cursor += written;
            remaining -= (size_t)written;
            continue;
        }
        if (written < 0 && errno == EINTR) {
            continue;
        }
        return -1;
    }
    return 0;
}

static int emit_event(int virtual_fd, uint16_t type, uint16_t code,
                      int32_t value) {
    struct input_event event;
    struct timeval now;
    memset(&event, 0, sizeof(event));
    gettimeofday(&now, NULL);
    event.input_event_sec = now.tv_sec;
    event.input_event_usec = now.tv_usec;
    event.type = type;
    event.code = code;
    event.value = value;
    if (write_all(virtual_fd, &event, sizeof(event)) != 0) {
        fprintf(stderr, "Virtual input write failed: %s\n", strerror(errno));
        return -1;
    }
    return 0;
}

static int emit_sync(int virtual_fd) {
    return emit_event(virtual_fd, EV_SYN, SYN_REPORT, 0);
}

static int emit_tap(int virtual_fd, uint16_t key_code) {
    if (emit_event(virtual_fd, EV_KEY, key_code, 1) != 0 ||
        emit_sync(virtual_fd) != 0) {
        return -1;
    }
    usleep(20000);
    if (emit_event(virtual_fd, EV_KEY, key_code, 0) != 0 ||
        emit_sync(virtual_fd) != 0) {
        return -1;
    }
    return 0;
}

/* Android keyevent goes through InputManager rather than a cloned keymap. */
static int run_android_keyevent(int android_keycode) {
    char code_text[16];
    pid_t pid;
    int status = 0;

    snprintf(code_text, sizeof(code_text), "%d", android_keycode);
    pid = fork();
    if (pid < 0) {
        return -1;
    }
    if (pid == 0) {
        int null_fd = open("/dev/null", O_RDWR | O_CLOEXEC);
        if (null_fd >= 0) {
            dup2(null_fd, STDOUT_FILENO);
            dup2(null_fd, STDERR_FILENO);
            close(null_fd);
        }
        execl("/system/bin/sh", "sh", "/system/bin/input", "keyevent",
              code_text, (char *)NULL);
        _exit(127);
    }
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
    }
    return WIFEXITED(status) && WEXITSTATUS(status) == 0 ? 0 : -1;
}

static int create_virtual_device(const char *name,
                                 const unsigned long *key_bits) {
    int fd = open("/dev/uinput", O_RDWR | O_CLOEXEC);
    struct uinput_user_dev setup;
    unsigned int key;
    bool ok = true;

    if (fd < 0) {
        fprintf(stderr, "Cannot open /dev/uinput: %s\n", strerror(errno));
        return -1;
    }
    if (ioctl(fd, UI_SET_EVBIT, EV_KEY) != 0) {
        ok = false;
    }
    for (key = 0; ok && key <= KEY_MAX; ++key) {
        if (bit_test(key_bits, key) && ioctl(fd, UI_SET_KEYBIT, key) != 0) {
            ok = false;
        }
    }
    /* These are needed even though they are not physical device keys. */
    if (ok && (ioctl(fd, UI_SET_KEYBIT, KEY_VOLUMEUP) != 0 ||
               ioctl(fd, UI_SET_KEYBIT, KEY_VOLUMEDOWN) != 0 ||
               ioctl(fd, UI_SET_KEYBIT, KEY_NEXTSONG) != 0 ||
               ioctl(fd, UI_SET_KEYBIT, KEY_PREVIOUSSONG) != 0)) {
        ok = false;
    }
    if (!ok) {
        fprintf(stderr, "Cannot configure uinput keys: %s\n", strerror(errno));
        close(fd);
        return -1;
    }

    memset(&setup, 0, sizeof(setup));
    snprintf(setup.name, sizeof(setup.name), "%s", name);
    setup.id.bustype = BUS_VIRTUAL;
    setup.id.vendor = VMC_VIRTUAL_VENDOR;
    setup.id.product = VMC_VIRTUAL_PRODUCT;
    setup.id.version = 1;
    if (write_all(fd, &setup, sizeof(setup)) != 0 ||
        ioctl(fd, UI_DEV_CREATE) != 0) {
        fprintf(stderr, "Cannot create virtual input device: %s\n",
                strerror(errno));
        close(fd);
        return -1;
    }
    return fd;
}

static bool is_our_virtual_device(int fd) {
    struct input_id id;
    memset(&id, 0, sizeof(id));
    return ioctl(fd, EVIOCGID, &id) == 0 && id.vendor == VMC_VIRTUAL_VENDOR &&
           id.product == VMC_VIRTUAL_PRODUCT;
}

static int set_grab(VmcDevice *device, bool grab) {
    if (device->fd < 0 || device->grabbed == grab) {
        return 0;
    }
    if (ioctl(device->fd, EVIOCGRAB, grab ? 1 : 0) != 0) {
        fprintf(stderr, "EVIOCGRAB(%d) failed for %s: %s\n", grab,
                device->path, strerror(errno));
        return -1;
    }
    device->grabbed = grab;
    return 0;
}

static void reset_keys(void) {
    size_t i;
    for (i = 0; i < VMC_ARRAY_SIZE(g_keys); ++i) {
        vmc_key_reset(&g_keys[i].state);
        g_keys[i].device_index = -1;
    }
}

static void close_device(VmcDevice *device) {
    if (device->fd >= 0) {
        set_grab(device, false);
        close(device->fd);
    }
    if (device->virtual_fd >= 0) {
        ioctl(device->virtual_fd, UI_DEV_DESTROY);
        close(device->virtual_fd);
    }
    device->fd = -1;
    device->virtual_fd = -1;
    device->grabbed = false;
    device->path[0] = '\0';
}

static int find_device(const char *path) {
    size_t i;
    for (i = 0; i < VMC_ARRAY_SIZE(g_devices); ++i) {
        if (g_devices[i].fd >= 0 && strcmp(g_devices[i].path, path) == 0) {
            return (int)i;
        }
    }
    return -1;
}

static void scan_devices(void) {
    DIR *directory = opendir("/dev/input");
    struct dirent *entry;
    if (directory == NULL) {
        fprintf(stderr, "Cannot open /dev/input: %s\n", strerror(errno));
        return;
    }

    while ((entry = readdir(directory)) != NULL) {
        char path[PATH_MAX];
        unsigned long event_bits[VMC_NBITS(EV_MAX)];
        unsigned long key_bits[VMC_NBITS(KEY_MAX)];
        struct input_id id;
        VmcDevice *device = NULL;
        size_t i;
        int fd;
        int virtual_fd;
        char name[UINPUT_MAX_NAME_SIZE];

        if (strncmp(entry->d_name, "event", 5) != 0) {
            continue;
        }
        if (snprintf(path, sizeof(path), "/dev/input/%s", entry->d_name) >=
            (int)sizeof(path)) {
            continue;
        }
        if (find_device(path) >= 0) {
            continue;
        }
        fd = open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0 || is_our_virtual_device(fd)) {
            if (fd >= 0) {
                close(fd);
            }
            continue;
        }
        memset(event_bits, 0, sizeof(event_bits));
        memset(key_bits, 0, sizeof(key_bits));
        memset(name, 0, sizeof(name));
        if (ioctl(fd, EVIOCGBIT(0, sizeof(event_bits)), event_bits) < 0 ||
            !bit_test(event_bits, EV_KEY) ||
            ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(key_bits)), key_bits) < 0 ||
            (!bit_test(key_bits, KEY_VOLUMEUP) &&
             !bit_test(key_bits, KEY_VOLUMEDOWN))) {
            close(fd);
            continue;
        }
        /* Grabbing a pointer/switch device without cloning it is unsafe. */
        if (bit_test(event_bits, EV_REL) || bit_test(event_bits, EV_ABS) ||
            bit_test(event_bits, EV_SW)) {
            fprintf(stderr, "Skipping mixed input device %s\n", path);
            close(fd);
            continue;
        }
        if (ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name) < 0) {
            snprintf(name, sizeof(name), "Android input device");
        }
        virtual_fd = create_virtual_device(name, key_bits);
        if (virtual_fd < 0) {
            close(fd);
            continue;
        }
        for (i = 0; i < VMC_ARRAY_SIZE(g_devices); ++i) {
            if (g_devices[i].fd < 0) {
                device = &g_devices[i];
                break;
            }
        }
        if (device == NULL) {
            close(virtual_fd);
            close(fd);
            fprintf(stderr, "Too many input devices; skipping %s\n", path);
            continue;
        }
        memset(&id, 0, sizeof(id));
        (void)ioctl(fd, EVIOCGID, &id);
        snprintf(device->path, sizeof(device->path), "%s", path);
        snprintf(device->name, sizeof(device->name), "%s", name);
        memcpy(device->key_bits, key_bits, sizeof(key_bits));
        device->fd = fd;
        device->virtual_fd = virtual_fd;
        device->grabbed = false;
        printf("Found volume device: %s (%s)\n", path, name);
        if (g_screen_off) {
            set_grab(device, true);
        }
    }
    closedir(directory);
}

static bool key_active_on_device(int device_index) {
    size_t i;
    for (i = 0; i < VMC_ARRAY_SIZE(g_keys); ++i) {
        if (g_keys[i].state.pressed &&
            g_keys[i].device_index == device_index) {
            return true;
        }
    }
    return false;
}

static bool any_key_active(void) {
    size_t i;
    for (i = 0; i < VMC_ARRAY_SIZE(g_keys); ++i) {
        if (g_keys[i].state.pressed) {
            return true;
        }
    }
    return false;
}

static void apply_screen_state(bool off) {
    size_t i;
    if (off == g_screen_off) {
        return;
    }
    g_screen_off = off;
    if (off) {
        reset_keys();
    }
    for (i = 0; i < VMC_ARRAY_SIZE(g_devices); ++i) {
        if (g_devices[i].fd < 0) {
            continue;
        }
        if (off || !key_active_on_device((int)i)) {
            set_grab(&g_devices[i], off);
        }
    }
    if (!off && any_key_active()) {
        printf("Screen ON during key press; completing pending gesture\n");
    } else {
        printf("Screen %s; volume interception %s\n", off ? "OFF" : "ON",
               off ? "enabled" : "disabled");
    }
}

static int runtime_for_code(uint16_t code) {
    if (code == KEY_VOLUMEUP) {
        return 0;
    }
    if (code == KEY_VOLUMEDOWN) {
        return 1;
    }
    return -1;
}

static uint16_t action_to_code(VmcAction action) {
    switch (action) {
        case VMC_ACTION_VOLUME_UP:
            return KEY_VOLUMEUP;
        case VMC_ACTION_VOLUME_DOWN:
            return KEY_VOLUMEDOWN;
        case VMC_ACTION_MEDIA_NEXT:
            return KEY_NEXTSONG;
        case VMC_ACTION_MEDIA_PREVIOUS:
            return KEY_PREVIOUSSONG;
        default:
            return 0;
    }
}

static int action_to_android_keycode(VmcAction action) {
    switch (action) {
        case VMC_ACTION_VOLUME_UP:
            return 24;
        case VMC_ACTION_VOLUME_DOWN:
            return 25;
        case VMC_ACTION_MEDIA_NEXT:
            return 87;
        case VMC_ACTION_MEDIA_PREVIOUS:
            return 88;
        default:
            return 0;
    }
}

static const char *action_name(VmcAction action) {
    switch (action) {
        case VMC_ACTION_VOLUME_UP:
            return "volume up";
        case VMC_ACTION_VOLUME_DOWN:
            return "volume down";
        case VMC_ACTION_MEDIA_NEXT:
            return "media next";
        case VMC_ACTION_MEDIA_PREVIOUS:
            return "media previous";
        default:
            return "none";
    }
}

static void dispatch_action(int key_index, VmcAction action) {
    int device_index;
    int android_code;
    uint16_t code;
    if (action == VMC_ACTION_NONE || key_index < 0 ||
        key_index >= (int)VMC_ARRAY_SIZE(g_keys)) {
        return;
    }
    android_code = action_to_android_keycode(action);
    if (android_code != 0 && run_android_keyevent(android_code) == 0) {
        printf("Action: %s (android input)\n", action_name(action));
        return;
    }

    device_index = g_keys[key_index].device_index;
    if (device_index < 0 || device_index >= (int)VMC_ARRAY_SIZE(g_devices) ||
        g_devices[device_index].virtual_fd < 0) {
        fprintf(stderr, "Action %s failed; no Android input or uinput path\n",
                action_name(action));
        return;
    }
    code = action_to_code(action);
    if (code != 0) {
        printf("Action: %s (uinput fallback)\n", action_name(action));
        emit_tap(g_devices[device_index].virtual_fd, code);
    }
}

static void release_grab_if_idle(int device_index) {
    if (device_index >= 0 && device_index < (int)VMC_ARRAY_SIZE(g_devices) &&
        !g_screen_off && g_devices[device_index].fd >= 0 &&
        !key_active_on_device(device_index)) {
        set_grab(&g_devices[device_index], false);
        printf("Pending gesture completed; input grab released\n");
    }
}

static void handle_volume_key(int device_index, uint16_t code, int32_t value,
                              int64_t now) {
    int key_index = runtime_for_code(code);
    VmcRuntimeKey *runtime;
    VmcResult result;
    if (key_index < 0 || value == 2) {
        return;
    }
    runtime = &g_keys[key_index];
    if (value == 1) {
        result = vmc_key_down(&runtime->state, now);
        if (result.accepted) {
            runtime->device_index = device_index;
            if (result.double_tap_candidate) {
                printf("Double-tap candidate; no custom double-tap action\n");
            }
        }
    } else if (value == 0) {
        result = vmc_key_up(&runtime->state, now);
        if (result.accepted) {
            dispatch_action(key_index, result.action);
            runtime->device_index = -1;
        }
    }
}

static void poll_long_presses(int64_t now) {
    size_t i;
    for (i = 0; i < VMC_ARRAY_SIZE(g_keys); ++i) {
        VmcResult result = vmc_key_poll(&g_keys[i].state, now);
        if (result.accepted) {
            dispatch_action((int)i, result.action);
        }
    }
}

static void handle_device_events(int device_index) {
    VmcDevice *device = &g_devices[device_index];
    struct input_event events[64];
    for (;;) {
        ssize_t bytes = read(device->fd, events, sizeof(events));
        size_t count;
        size_t i;
        if (bytes < 0) {
            if (errno == EINTR) {
                continue;
            }
            if (errno != EAGAIN && errno != EWOULDBLOCK) {
                fprintf(stderr, "Input read failed on %s: %s\n", device->path,
                        strerror(errno));
                close_device(device);
                reset_keys();
            }
            return;
        }
        if (bytes == 0) {
            return;
        }
        count = (size_t)bytes / sizeof(events[0]);
        for (i = 0; i < count; ++i) {
            struct input_event *event = &events[i];
            int key_index;
            bool pending_key;
            if (!device->grabbed) {
                continue;
            }
            key_index = runtime_for_code(event->code);
            pending_key = event->type == EV_KEY && key_index >= 0 &&
                          g_keys[key_index].state.pressed &&
                          g_keys[key_index].device_index == device_index;
            if (key_index >= 0 && (g_screen_off || pending_key)) {
                handle_volume_key(device_index, event->code, event->value,
                                  monotonic_ms());
                release_grab_if_idle(device_index);
            } else if (event->type == EV_KEY || event->type == EV_SYN) {
                /* Preserve power and every other cloned key on this device. */
                emit_event(device->virtual_fd, event->type, event->code,
                           event->value);
            }
        }
        if ((size_t)bytes < sizeof(events)) {
            return;
        }
    }
}

static int calculate_timeout(int64_t now, int64_t next_screen,
                             int64_t next_rescan) {
    int64_t earliest = next_screen < next_rescan ? next_screen : next_rescan;
    size_t i;
    int64_t remaining;
    for (i = 0; i < VMC_ARRAY_SIZE(g_keys); ++i) {
        int64_t deadline = vmc_key_deadline(&g_keys[i].state);
        if (deadline >= 0 && deadline < earliest) {
            earliest = deadline;
        }
    }
    remaining = earliest - now;
    if (remaining < 0) {
        return 0;
    }
    if (remaining > 1000) {
        return 1000;
    }
    return (int)remaining;
}

static void cleanup(void) {
    size_t i;
    apply_screen_state(false);
    for (i = 0; i < VMC_ARRAY_SIZE(g_devices); ++i) {
        close_device(&g_devices[i]);
    }
}

int main(int argc, char **argv) {
    const char *config_path = NULL;
    struct sigaction action;
    size_t i;
    int64_t next_screen;
    int64_t next_rescan;

    if (argc > 1 &&
        (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0)) {
        printf("Usage: volume_music_daemon [config.conf]\n");
        printf("Requires root, /dev/input and /dev/uinput.\n");
        return 0;
    }
    if (argc > 1) {
        config_path = argv[1];
        load_config(config_path);
    }
    if (geteuid() != 0) {
        fprintf(stderr, "This daemon must run as root.\n");
        return 1;
    }

    memset(&action, 0, sizeof(action));
    action.sa_handler = on_signal;
    sigemptyset(&action.sa_mask);
    sigaction(SIGTERM, &action, NULL);
    sigaction(SIGINT, &action, NULL);
    signal(SIGPIPE, SIG_IGN);
    setvbuf(stdout, NULL, _IOLBF, 0);
    setvbuf(stderr, NULL, _IOLBF, 0);

    for (i = 0; i < VMC_ARRAY_SIZE(g_devices); ++i) {
        g_devices[i].fd = -1;
        g_devices[i].virtual_fd = -1;
    }
    vmc_key_init(&g_keys[0].state, VMC_ACTION_VOLUME_UP,
                 VMC_ACTION_MEDIA_NEXT, g_config.long_press_ms,
                 g_config.double_tap_ms);
    vmc_key_init(&g_keys[1].state, VMC_ACTION_VOLUME_DOWN,
                 VMC_ACTION_MEDIA_PREVIOUS, g_config.long_press_ms,
                 g_config.double_tap_ms);
    reset_keys();

    printf("Starting: long=%dms double=%dms screen-poll=%dms\n",
           g_config.long_press_ms, g_config.double_tap_ms,
           g_config.screen_poll_ms);
    scan_devices();
    apply_screen_state(query_screen_off() != 0);
    next_screen = monotonic_ms() + g_config.screen_poll_ms;
    next_rescan = monotonic_ms() + VMC_RESCAN_MS;

    while (g_running) {
        struct pollfd poll_fds[VMC_MAX_DEVICES];
        int poll_indices[VMC_MAX_DEVICES];
        int count = 0;
        int timeout;
        int poll_result;
        int64_t now = monotonic_ms();

        for (i = 0; i < VMC_ARRAY_SIZE(g_devices); ++i) {
            if (g_devices[i].fd >= 0) {
                poll_fds[count].fd = g_devices[i].fd;
                poll_fds[count].events = POLLIN;
                poll_fds[count].revents = 0;
                poll_indices[count] = (int)i;
                ++count;
            }
        }
        timeout = calculate_timeout(now, next_screen, next_rescan);
        poll_result = poll(poll_fds, (nfds_t)count, timeout);
        if (poll_result < 0 && errno != EINTR) {
            fprintf(stderr, "poll failed: %s\n", strerror(errno));
            usleep(100000);
        }
        now = monotonic_ms();

        if (now >= next_screen) {
            apply_screen_state(query_screen_off() != 0);
            next_screen = monotonic_ms() + g_config.screen_poll_ms;
        }
        if (poll_result > 0) {
            int p;
            for (p = 0; p < count; ++p) {
                if (poll_fds[p].revents != 0) {
                    handle_device_events(poll_indices[p]);
                }
            }
        }
        poll_long_presses(monotonic_ms());
        if (now >= next_rescan) {
            scan_devices();
            next_rescan = monotonic_ms() + VMC_RESCAN_MS;
        }
    }

    cleanup();
    printf("Stopped cleanly\n");
    return 0;
}
