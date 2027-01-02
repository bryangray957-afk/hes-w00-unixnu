# HONOR WIN Pad · macOS 27.3

[简体中文](README.md) · [Board guide](hes/PORT.md) · [Driver notes](hes/DRIVERS.md)

This UniXNU port boots macOS 27.3 (26C5035r) on the HONOR WIN Pad HES-W00 (SM8850P, Adreno 840). Finder, Dock, landscape touch, manual brightness and Wi-Fi have worked on hardware.

## Hardware highlights

- **240 Hz display** · The 2304 × 1440 panel works at its highest refresh rate. Switching between 60 and 165 Hz has also been tested. Application frame rates vary with workload.
- **Bluetooth** · A keyboard connected and typed successfully on `krTnEO`. Bluetooth audio and automatic reconnection after reboot still need separate tests.
- **[Iris VPU 4.0](hes/video/README.md)** · Hardware video decoding works on the tablet. The decoder reported 456 output frames on `YGn1MX`. Codec and resolution coverage remains open.
- **USB and cooling** · Both ends negotiated a 5 Gb/s USB link. The fan reported 6,996 and 7,151 rpm at a target of 7,000 rpm.

On the first `krTnEO` boot, the display stopped updating after about four minutes. Rebooting the same build restored desktop rendering. See the [device logs and observations](hes/DRIVERS.md).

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
