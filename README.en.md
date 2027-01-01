# HONOR WIN Pad · macOS 27.3

[简体中文](README.md) · [Board guide](hes/PORT.md) · [Driver notes](hes/DRIVERS.md)

This experimental UniXNU port boots macOS 27.3 (26C5035r) on the HES-W00 (SM8850P, Adreno 840). Finder and Dock have appeared on hardware. Landscape touch, manual brightness and Wi-Fi have worked across test builds. The 2304 × 1440 panel has switched between 60 and 165 Hz, though transitions can fail and scrolling can stall.

On F5YoQz, both the tablet running macOS and the connected Mac reported a **5 Gb/s USB link**. File transfer throughput remains unmeasured. The fan returned multiple tachometer readings, and the panel switched between 60 and 165 Hz in both directions. The panel device tree carries six stock DFPS timings (60/90/120/165/185/240 Hz); since `GUNeI2` the display work loop switches between a quiet 60 Hz mode and the startup-confirmed high rate with the stock LP DCS commands, and the device log already records confirmed switches and failed-switch rollback. Lamp power and the ADSP service were previously gated on the audio graph, so an audio init failure also silenced the lighting service; the current candidate build (`M0JBft`) decouples both, pending on-device verification. An earlier build, qWxOkF, rebooted after the desktop went black. The cause remains unknown.

On the Qs8sRT test build, touch and both haptic actuators responded. The standalone Bluetooth panel found the test accessory, while System Settings did not. Hardware video decoding produced output alongside firmware errors. Chassis lighting did not turn on.

The [January 1 audit](hes/AUDIT-61b17e2.md) covers 64 findings. The team changed code for 60, implemented a temporary solution for one and found insufficient evidence for three. The source update covers USB connection detection, display diagnostics and [XNU timeout handling](hes/patches/xnu/PATCHES.md). See [desktop history](hes/BALDUR.md) and [daily board configuration](hes/board-daily.toml).

> This is a source release. It excludes boot images, proprietary firmware and macOS files. The experimental Data volume is temporary. Reusing another device’s disk layout can cause data loss or prevent booting.

## Offline tests

On an Apple Silicon Mac with Xcode, the macOS SDK and Python 3.11 or newer, run the following from the repository root without connecting a tablet.

```sh
PYTHON=python3 bash hes/test-offline.sh
```

See [extended tests](hes/PORT.md#offline-tests) for additional dependencies. Remove serial numbers, credentials and network identifiers before sharing logs.

## Repositories

| Repository | Contents |
| --- | --- |
| [UniXNU-Honor-Win-Pad](https://github.com/xiangyongjun/UniXNU-Honor-Win-Pad) | This fork: Honor Win Pad adaptation work |
| [UniXNU](https://github.com/UniXNU/UniXNU) | Build tools, component catalog, ARM64 support, OS profiles, UEFI package, documentation |
| [UniXNU-sm8850-common](https://github.com/Sunshineix/UniXNU-sm8850-common) | HES shared SM8850 support |
| [UniXNU-iceland](https://github.com/zhangxucheng018/UniXNU-iceland) | Adreno 840 reference |
| [UniXNU-sm8550-common](https://github.com/UniXNU/UniXNU-sm8550-common) | Shared SM8550 support |
| [UniXNU-sheng](https://github.com/UniXNU/UniXNU-sheng) | Xiaomi Pad 6S Pro |
| [uefi-sheng](https://github.com/UniXNU/uefi-sheng) | UEFI firmware for the Xiaomi Pad 6S Pro |

The repository root retains the upstream framework. See the [HES board guide](hes/README.md) for the separate pinned sources used by HES.

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md).

The macOS 27 profile follows [macOS-DroidVM](https://github.com/Droid-VM/macOS-DroidVM), the DroidVM port booted with UniXNU, for its kernel patches (the union root volume, code signature pages on a 4K kernel, the 24 MHz timebase, the realtime and mmap fixes, exec denial) and for the account setup in the Data seed.

## License

BSD-2-Clause-Patent. See [LICENSE](LICENSE).
