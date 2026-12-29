# Milestone 2：真机只读采集

目标是填掉 `board.toml` 里全部 `TODO_LIVE_ADB`。本阶段**不刷写、不擦除、不改锁状态**，也不试探 `fastboot oem` 命令。
`TODO_FIRST_UEFI` 不在本阶段范围内，见第 3 关。

## 第 0 关：解锁与引导状态

> **已完成。** 结果：`unlocked: yes`，`fastboot boot` 返回 `unknown command`，Android 仍报已锁（伪回锁）。
> 详见 `docs/hardware-evidence.md` 的 Gate 0 一节。以下步骤保留作参考。

完成这一关之前，不要尝试任何自定义镜像。

```sh
adb shell getprop ro.boot.flash.locked
adb shell getprop ro.boot.verifiedbootstate
adb shell getprop ro.boot.vbmeta.device_state
adb shell getprop ro.boot.slot_suffix
adb reboot bootloader
fastboot getvar all
```

| 结果 | 判断 |
| --- | --- |
| `flash.locked=0` 且 `orange` | 状态一致，可进入 `fastboot boot` 可行性评估 |
| `flash.locked=1` 或 `green` | 视为已锁，停止 |
| Android 与 fastboot 说法不一致 | 疑似“伪回锁”，停止并查明原因 |

`fastboot boot` 能否用无法只读证明。首个试验镜像应是**原厂 `boot_a` 本身**，不是自制 UEFI。
AVB footer、属性缺失也会导致拒绝：见 `refs/onepluspad-2pro-macos/docs/BUILD.md` 和 `refs/UniXNU/docs/zh/devices/baldur.md:1586`。

## 第 1 关：无需 root

```sh
adb shell cat /proc/version
adb shell cat /proc/meminfo
adb shell "cat /sys/devices/soc0/soc_id /sys/devices/soc0/revision /sys/devices/soc0/machine"
adb shell dumpsys display
adb shell dumpsys input
adb shell getprop
```

## 第 2 关：通常需要 root

先确认已有 root 途径。不要为了采集而刷 `init_boot`，除非已验证可以恢复。

| 字段 | 命令或路径 |
| --- | --- |
| `msm_id`、`pmic_id`、`base_dtb` | `/proc/device-tree/qcom,msm-id`、`qcom,board-id`、`qcom,pmic-id` |
| 完整实时设备树 | `/sys/firmware/fdt`，拉回后用 `dtc -I dtb -O dts` 反编译 |
| `ram_banks`、`dram_size`、`owned_memory_size` | 实时 FDT 的 `memory` 节点；`/proc/iomem`（非 root 时地址显示为 0） |
| `panel` | `/proc/cmdline`、`/proc/bootconfig` 中的 `msm_drm.dsi_display0` |
| `controller`、`spi_bus` | `/sys/bus/spi/devices/*/modalias`；`dmesg` 中的 thp 日志；FDT 父节点 |
| `wifi` | `/sys/bus/pci/devices/*/{vendor,device}`；`dmesg` 中的 cnss 日志 |
| `audio_amplifier`、`audio_codec` | `/proc/asound/cards`、`/sys/bus/i2c/devices/*/name`、`/sys/bus/soundwire/devices/` |
| `haptics` | `/sys/bus/i2c/devices/*/name` |
| `fan_gpio_controller` | 实时 FDT 中 `thermal_fan` 的 `pwm-gpios` phandle |
| `charger` | `/sys/class/power_supply/*/uevent`、`dmesg` |
| GPU speed-bin、频点、chip id | `/sys/class/kgsl/kgsl-3d0/{gpu_model,gpu_available_frequencies}` 与实时 FDT |
| 清单：GPU、触控、Wi-Fi、ADSP 固件 | 只记录 `/vendor/firmware` 中的路径与 SHA-256，不要提交文件 |

## 第 3 关：Android 里拿不到的值

| 字段 | 来源 |
| --- | --- |
| `framebuffer_base/stride/format` | 首个能运行的 UEFI 打印 GOP Mode。实时 FDT 的 splash 节点只能确认保留窗口 |
| `load_base` | 首个 BootShim 记录自身运行地址（`adr`）。在此之前保持 `TODO_FIRST_UEFI` |

## 采集物处理

序列号、ECID、MAC、IMEI 等不要进入 Git。原始文件放进被忽略的 `sysinfo/`，文档里只写脱敏结论。
