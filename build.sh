#!/bin/sh
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ZIG=${ZIG:-zig}
COMMON="-O2 -static -Wall -Wextra -Werror -std=c11 -D_FILE_OFFSET_BITS=64"

mkdir -p "$ROOT/bin/arm64-v8a" "$ROOT/bin/armeabi-v7a" "$ROOT/tests/build"
TEST_EXT=""
[ "${OS:-}" = "Windows_NT" ] && TEST_EXT=".exe"
TEST_BIN="$ROOT/tests/build/test_state_machine$TEST_EXT"
$ZIG cc $COMMON -target aarch64-linux-musl \
  "$ROOT/src/volume_music_daemon.c" "$ROOT/src/key_state_machine.c" \
  "$ROOT/src/screen_state.c" \
  -o "$ROOT/bin/arm64-v8a/volume_music_daemon" -s
$ZIG cc $COMMON -target arm-linux-musleabihf \
  "$ROOT/src/volume_music_daemon.c" "$ROOT/src/key_state_machine.c" \
  "$ROOT/src/screen_state.c" \
  -o "$ROOT/bin/armeabi-v7a/volume_music_daemon" -s
$ZIG cc -Wall -Wextra -Werror -std=c11 \
  "$ROOT/tests/test_state_machine.c" "$ROOT/src/key_state_machine.c" \
  -o "$TEST_BIN"
$ZIG cc -Wall -Wextra -Werror -std=c11 \
  "$ROOT/tests/test_screen_state.c" "$ROOT/src/screen_state.c" \
  -o "$ROOT/tests/build/test_screen_state$TEST_EXT"
"$TEST_BIN"
"$ROOT/tests/build/test_screen_state$TEST_EXT"
