# LinYi

A lightweight screen-off music control module for KernelSU.

LinYi 是一个基于 KernelSU 的熄屏音乐控制模块，通过音量键实现音乐切换与音量调节。

## Features

- Screen-off volume control
- Long press Volume Up to skip to the next track
- Long press Volume Down to play the previous track
- Preserve native double-tap behavior
- Preserve normal button behavior while the screen is on
- Configurable key press timing
- ARM64 and ARM32 support
- Native C daemon

## Key Mapping

| Action | Function |
| --- | --- |
| Short press Volume Up | Volume Up |
| Short press Volume Down | Volume Down |
| Long press Volume Up | Next Track |
| Long press Volume Down | Previous Track |

## Requirements

- Android device with KernelSU
- Root access
- arm64-v8a or armeabi-v7a

## Installation

1. Download the latest module ZIP from Releases.
2. Open KernelSU Manager.
3. Flash the module.
4. Reboot your device.

## Configuration

Edit `config.conf` in the module directory.

```ini
LONG_PRESS_MS=500
DOUBLE_TAP_MS=300
SCREEN_POLL_MS=300
```

| Parameter | Default | Description |
| --- | --- | --- |
| LONG_PRESS_MS | 500 | Long press threshold (ms) |
| DOUBLE_TAP_MS | 300 | Double tap detection interval (ms) |
| SCREEN_POLL_MS | 300 | Screen state polling interval (ms) |

## Architecture

- Native C daemon
- Linux input event handling
- uinput virtual input device
- Screen state detection
- Key state machine

## Troubleshooting

Module log:

```
/data/adb/modules/linyi/daemon.log
```

When reporting an issue, please include:

- Device model
- Android version
- KernelSU version
- Module version
- Relevant logs

## Version

v1.0.2

## Author

鹅吉西山

## Disclaimer

Device and ROM compatibility may vary. Please use at your own risk.
