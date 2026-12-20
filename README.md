<p align="center">
  <img src="webroot/banner.png" alt="JX Tweaks" width="100%">
</p>

# JX Tweaks

A root module for Android (KernelSU, APatch, Magisk) that tunes a game only while it runs, only where measurements show a bottleneck, and restores everything when the game exits.

Version: V1.3. Author: Jv3xz0.

## Download

Latest release: **https://jxpanel.vercel.app/files/jx-tweaks/latest**

Only use that link, or a zip you built yourself from this repository.

## How it works

1. Nothing is applied at boot. JXDaemon starts after Android reports boot completed.
2. The daemon watches the top-app cgroup. Only apps marked in the Games tab count as games.
3. When a marked game starts, it measures a baseline: frame pacing from SurfaceFlinger, per-core load and clocks, GPU load, pressure stall data, storage latency, interrupts and thread placement.
4. It names the bottleneck and tests one matching tweak at a time. A tweak stays only if frame times measurably improve. Neutral or worse results are reverted immediately.
5. Every write is journaled before it happens and checked afterwards. On game exit, crash, restart or thermal limit, the journal is replayed. Values that Android or another service changed in the meantime are left alone.

## Features

- Two profiles per game, Balanced and Performance. Both apply the same tunes at game start. Performance pins CPU and GPU clocks to maximum and sets the performance governor. Balanced sets CPU floors to 60% and keeps the stock CPU governor.
- Pressure manager watches memory and I/O pressure during a game. It closes only cached background apps, largest first and a few at a time, leaves the game, home launcher and keyboard alone, and backs off under critical memory pressure.
- WebUI with live readings, per-game settings, an analysis view and a Success/Error log.
- Per-game Disable Thermal Throttling and Do Not Disturb switches.
- Per-game Enable Downscaling, from 0.10x to 1.00x in 0.05 steps, through Android's GameManager.
  - Applied at game start. The game restarts once.
  - Restored to 1.00x when the game exits, the daemon stops, or after a crash.
  - The device decides the accepted range. Stock Android accepts 0.30x to 0.90x on Android 13 and newer. Android 12 cannot be verified and is reported as unsupported.
  - Works without Apply Tweaks.
- Per-game Lock Refresh Rate. The dropdown lists only the rates the panel reports. The lock is held while the game runs and the original setting is restored afterwards. Some phones use their own refresh rate control and ignore the lock. JX Tweaks reports it when the display does not follow.
- Match timeline sampling every 2 seconds. Can be turned off.
- Installer conflict check. A module that runs in the background and rewrites the same kernel settings is named, with the reason. Vol Up continues and uninstalls it (removed at reboot). Vol Down continues and keeps it. With no key press, the 20 second prompt times out, continues, and uninstalls the conflicting module.

Tweak groups: CPU floor, CPU rate, top-app uclamp, GPU floor, memory reclaim, memory swap, I/O read-ahead, I/O scheduler and SoC tuning. Groups the device does not support are skipped automatically.

## Requirements

Derived from `customize.sh`, `module.prop`, `update-binary` and the daemon source.

| Item | Requirement |
| --- | --- |
| Android | 8.0 or newer (API 26) |
| Root | KernelSU, APatch, or Magisk 20.4 or newer |
| Architecture | arm64 or arm. The bundled binary is arm64-v8a. The installer tests each bundled ABI and uses the first that runs. Phones with 32-bit Android need an armeabi-v7a binary built on the phone |
| Kernel | `/proc/stat`, `/proc/meminfo` and cpufreq policies exposed |
| Android tools | `getprop`, `pm`, `cmd`, `dumpsys`, `settings` |
| WebUI | KernelSU or APatch manager, or a Magisk WebUI host such as MMRL or WebUI X |

SoC detection covers Qualcomm, MediaTek, Unisoc, Exynos, Tensor and Kirin. SoC-specific tuning exists for Qualcomm, MediaTek, Exynos, Tensor and Unisoc. The installer runs a compatibility check and skips unsupported optional tweaks.

This table reflects what the code supports. It does not mean every device has been tested.

## Installation

1. Download the zip from the link above.
2. Flash it as a module in KernelSU, APatch or Magisk.
3. Reboot.
4. Open the module WebUI and mark your games in the Games tab.

Module id: `jxtweaks`. State lives in `/data/adb/jxtweaks`. Uninstalling stops the daemon, restores changed values and removes that folder.

## Usage

- **Home**: live device readings and daemon status.
- **Games**: mark games, pick Balanced or Performance, toggle per-game options.
- **Debug**: bottleneck analysis and the Success/Error log, with filter, copy and refresh.

Tweaks are restored about 8 seconds after you leave the game, so a quick app switch does not trigger a full reapply.

## Configuration

Defaults live in `engine/profiles/common.conf`. JXProfiler writes the active profile to `/data/adb/jxtweaks/active.conf`.

| Key | Effect |
| --- | --- |
| `timeline=0` | Turns off match timeline sampling |
| `priority=0` | Turns off game process priority boost (`nice -10` and best-effort high I/O priority) |
| `adaptive=1` | Enables measured trials. Without it, saved Max profiles load as Performance |
| `verify.allowUnverified=1` | Allows applying tweaks when no frame data is available |

Apps listed in `notifList.txt` (copied to `/data/adb/jxtweaks` on install) are moved to the foreground cpuset while a game runs. Background cpusets are limited to two little cores during a game.

## Warnings

- With Disable Thermal Throttling on, battery overcurrent protection is also stopped (only at 30% battery or more) and thermal zones switch to the `user_space` governor (or `step_wise` when the kernel lacks it) and CPU/GPU cooling states are released. JXDaemon applies no temperature back-off of its own below the 47 C battery cutoff, and the Android thermal status is held at none. Kernel and hardware emergency protection is not touched.
- Background apps are closed only when free memory is low for the phone's RAM size. During a game this is rechecked at most every 60 seconds on low-RAM devices and every 120 seconds on other devices, at most 12 apps per game, and on low-RAM phones an app that was closed once is not closed again in the same game. When the kernel exposes per-app reclaim (`/proc/PID/reclaim`), the next largest cached apps are compacted instead of closed at game start, only while memory is tight or pressure reaches 5% some / 1% full.
- You are responsible for what you change on your device. See [TOS.md](TOS.md).

## Known limitations

- No FPS gain is promised. A tweak stays only when it measures better on your device.
- Frame data comes from `SurfaceFlinger --latency`. When that returns no frames, `--timestats` is used instead, with 1 ms histogram resolution. With no frame data, nothing is applied unless `verify.allowUnverified=1` is set.
- Write-only controls are reported as unverified, and their restore cannot be confirmed.
- Block iostats are turned off, so storage latency detail may show as unavailable. Vendor FPSGO and SoC scheduler controls are left stock.
- GPU load shows as unavailable until a source reports a value above zero.
- IRQ affinity and thread affinity are monitored, never forced.
- The effect of the SoC controls on frame pacing is not benchmarked.
- The page cache is not dropped at game start.

## Building from source

The flashable zip contains the compiled daemon and no sources.

Cross-compile on a PC with the Android NDK (r23 or newer):

```sh
ANDROID_NDK_HOME=/path/to/ndk sh engine/build.sh package
```

Build natively on the phone in Termux (`pkg install clang zip`):

```sh
sh engine/build.sh native && sh engine/build.sh package
```

Run host tests (needs gcc, make, python3, node, zip, and root for the fake uid checks):

```sh
sh engine/build.sh test
```

Output: `JXTweaks-V1.zip` in the project root.

## Project layout

```
engine/daemon      JXDaemon sources (C) and tests
engine/jxprofiler  JXProfiler shell component
engine/profiles    common, mediatek and unisoc profile values
engine/build.sh    test, build and package script
webroot            WebUI
```

## License

Apache License 2.0. Use of the project and its downloads is also covered by the [Terms of Service](TOS.md).

Author: Jv3xz0.