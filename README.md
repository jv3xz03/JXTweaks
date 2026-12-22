<p align="center">
  <img src="webroot/banner.png" alt="JX Tweaks" width="100%">
</p>

# JX Tweaks

A root module for Android (KernelSU, APatch, Magisk) that tunes your phone while a game runs and restores the changes when the game exits.

Version: **V1.4**. Author: **Jv3xz0**.

## What's new in V1.4

- JXDaemon is rewritten in Rust (previously C).
- New Cargo based build through `engine/build.sh`, on a PC or directly in Termux.
- Disable Thermal Throttling now has no temperature cutoff for the whole game session. Read the [warning](#thermal-warning) before using it.

## Download

Latest release: **https://jxpanel.vercel.app/files/jx-tweaks/latest**

Only use that link, or a zip you built yourself from this repository.

## Installation

1. Flash the zip as a module in KernelSU, APatch or Magisk.
2. Reboot.
3. Open the module WebUI and set up your games in the **Games** tab.

Module id: `jxtweaks`. Data and logs live in `/data/adb/jxtweaks`. Uninstalling stops the daemon, restores changed values and removes that folder.

## Requirements

| Item | Requirement |
| --- | --- |
| Android | 8.0 or newer (API 26) |
| Root | KernelSU, APatch, or Magisk 20.4 or newer |
| Architecture | arm64-v8a, armeabi-v7a, riscv64, x86 or x86_64, if the zip has that binary. The installer follows the device ABI order |
| Kernel | `/proc/stat`, `/proc/meminfo` and cpufreq controls exposed |
| WebUI | KernelSU or APatch manager, or a Magisk WebUI host such as MMRL or WebUI X |

SoC detection covers Qualcomm, MediaTek, Unisoc, Exynos, Tensor and Kirin. SoC specific tuning exists for all of them except Kirin. Unsupported tweaks are skipped. This reflects what the code handles, not a list of tested devices.

## How it works

1. Nothing is applied during boot. JXDaemon starts after Android finishes booting.
2. Only apps you enable in the Games tab count as games.
3. When a game starts, background apps are closed (see [Start cleanup](#start-cleanup)) and its profile is applied right away.
4. About 3 minutes later, JXDaemon measures frame pacing and system load for a short window and logs the result.
5. When the game exits, the original values are restored.

With `adaptive=1`, the Balanced profile instead measures a baseline first, tests one tweak at a time, and keeps only the tweaks that improve frame times.

A brief exit does not end the session. Pressing Back by mistake, a permission dialog, an overlay or turning the screen off keeps it running.

### Restore safety

- Every change is recorded in a journal before it is written.
- The journal is replayed on game exit, daemon stop, or recovery after a crash.
- Values that Android or another service changed in the meantime are left alone.

### Anti Conflict

While a game runs, the values set by JX Tweaks are locked and watched. If another module rewrites one, it is put back. Modules that tune the same CPU, GPU, memory or I/O values may not work during a game.

### Start cleanup

At the start of every game session, JX Tweaks closes cached apps, the Play Store and every other running third party app. The game, the keyboard and the home launcher are kept. Notifications from closed apps can arrive late. There is no switch for this.

## Profiles

| | Balanced | Performance |
| --- | --- | --- |
| CPU clocks | Minimum raised to about 60% | Held at maximum |
| CPU governor | Stock | `performance` |
| GPU clocks | Minimum raised to about 60% | Held at maximum |
| Top app uclamp | 40 | 100 |

The device or its vendor services can still cap clocks. The log reports whether the Performance lock holds.

Tweak groups: CPU floor, CPU rate, top app uclamp, GPU floor, memory reclaim, memory swap, I/O read ahead, I/O scheduler and SoC tuning.

## WebUI

- **Home**: live device readings and daemon status.
- **Games**: per app switches and profile.
  - Apply Tweaks
  - Turn on DND. Left alone if DND is already on.
  - Disable Thermal Throttling
  - Enable Downscaling, through Android GameManager. The device decides which values it accepts. The game is closed once, so reopen it within 90 seconds. Not supported on Android 12.
  - Lock Refresh Rate, limited to the rates your panel reports. Some phones ignore it.
- **Debug**: frame pacing, match timeline, bottlenecks, scheduling and interrupts, memory and storage pressure, unsupported tweaks, and the Success/Error log with copy and refresh.

## Thermal warning

**Disable Thermal Throttling removes every JX Tweaks temperature limit until the game exits.**

- There is no CPU, GPU or battery cutoff and no back off, even if a temperature cannot be read.
- Thermal services are stopped, thermal zones are bypassed or disabled, CPU and GPU cooling states are held at 0, and the Android thermal status is held at none.
- On MediaTek, battery overcurrent and low battery throttling are also stopped, at any charge level.
- A disabled zone can lose its kernel critical temperature shutdown.
- Overheating can swell or ignite the battery and damage the phone. Do not play while charging.

Stock thermal control returns on game exit, daemon stop or restart, or when you turn the switch off.

With the switch off, JX Tweaks restores its tweaks near its own limits: CPU and GPU 90 C and battery 44 C, or 85 C, 85 C and 43 C on MediaTek and Unisoc.

## Configuration

Settings live in `engine/profiles` inside `/data/adb/modules/jxtweaks`. `common.conf` holds the defaults, and `mediatek.conf` or `unisoc.conf` override them on those chipsets.

`/data/adb/jxtweaks/active.conf` is generated from these files at every boot, so do not edit it. A module update replaces the profile files.

| Key | Default | Effect |
| --- | --- | --- |
| `adaptive` | `0` | `1` enables measured trials for Balanced |
| `cleanup` | `0` | `1` lets the memory pressure manager trim and close cached apps during a game. Separate from start cleanup |
| `timeline` | `1` | `0` turns off the match timeline |
| `priority` | `1` | `0` turns off the game process priority boost |
| `verify.allowUnverified` | `1` | In adaptive mode, `0` applies nothing when frame data is unavailable |

## Command line

Run these in a root shell:

```sh
daemon=/data/adb/modules/jxtweaks/engine/jxdaemon
$daemon version
$daemon ctl status
$daemon log 200
```

To stop the daemon and restore leftover changes:

```sh
$daemon ctl stop
$daemon recover
```

The daemon starts again after a reboot.

## Building from source

| Item | Requirement |
| --- | --- |
| Rust | 1.78 or newer. The only dependency is the `libc` crate |
| On a phone | Termux with `rust` and `zip` |
| On a PC | Linux or macOS, Android NDK r23 or newer, `zip` |

Other ABIs require their corresponding Rust standard libraries (such as `rust-std-armv7-linux-androideabi`) and `ndk-multilib`.

### On the phone (Termux)

Keep the project inside the Termux home folder. Cargo cannot run its build programs from `/sdcard`.

```sh
pkg install rust zip
cd ~/JXTweaks
sh engine/build.sh native
sh engine/build.sh package
```

### On a PC

```sh
rustup target add aarch64-linux-android armv7-linux-androideabi
export ANDROID_NDK_HOME=/path/to/ndk
sh engine/build.sh daemon
sh engine/build.sh package
```

The output is `JXTweaks-V1.4.zip` in the project root. It contains the compiled daemon, not the Rust sources.

### Build commands

| Command | Does |
| --- | --- |
| `test` | Runs the Rust unit tests on the build machine |
| `daemon` | Cross compiles for `arm64-v8a` and `armeabi-v7a` |
| `native` | Compiles on the phone, for every ABI its Rust and clang can build. Others are skipped |
| `package` | Creates the flashable zip |

`package` uses the binary already in `engine/bin`. After changing daemon code, run `daemon` or `native` again first.

### Build variables

| Variable | Default | Use |
| --- | --- | --- |
| `ANDROID_NDK_HOME` or `ANDROID_NDK_ROOT` | none | NDK path for `daemon` |
| `JX_API` | `24` | Compiler API level for `daemon` and cross ABIs in `native` (riscv64 uses 35) |
| `CARGO_TARGET_DIR` | `engine/daemon/target` | Cargo output folder |

## Project layout

```
engine/daemon       JXDaemon source (Rust) and tests
engine/jxprofiler   Profile generator script
engine/profiles     Profile values
engine/build.sh     Test, build and package script
webroot             WebUI
customize.sh        Installer
service.sh          Starts the daemon and runs start cleanup
uninstall.sh        Restore and cleanup
module.prop         Module information
```

## Known limitations

- No FPS gain is promised. Game caps, GPU limits and heat can still hold FPS down.
- Some controls are write only, so their restore cannot be confirmed.
- Vendor frame boosters such as FPSGO are left stock.
- IRQ and thread affinity are monitored, never forced.

## Support

Telegram: https://t.me/jxmodules

## Credits

JX Tweaks began as a fork of Encore Tweaks by Rem01Gaming. Developed and maintained by Jv3xz0.

## License

Apache License 2.0, see [LICENSE](LICENSE). Use of the project and its downloads is also covered by the [Terms of Service](TOS.md).
