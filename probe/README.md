# `HES-W00` Stage 1 只读 UEFI 探针（`hes-probe.efi`）

这是一个极简、无外部依赖、**100% 只读**的 ARM64 UEFI PE/COFF 应用程序（`EFI_APPLICATION`），设计用于通过本机 `0_efisp.img` 内建的 **KernelBL** 在纯内存中运行，**不刷写 `boot_a`、`boot_b`、`vbmeta` 或任何 UFS 分区**。

## 采集内容（全部只读）
- `ST_REV`、`FW_REV`、`FirmwareVendor`
- `CurrentEL`、`CNTFRQ_EL0`、当前运行 `PC`、`MIDR_EL1`、`MPIDR_EL1` 及 EL1/EL2 控制寄存器
- `EFI_LOADED_IMAGE_PROTOCOL`：`ImageBase`、`ImageSize`、`ParentHandle`、`DeviceHandle`
- `EFI_GRAPHICS_OUTPUT_PROTOCOL`：`FrameBufferBase`、`FrameBufferSize`、分辨率、`PixelsPerScanLine` (stride)、`PixelFormat` 与像素掩码（**绝不向显存写入或调用 `SetMode`/`Blt`**）
- `ConfigurationTable`：`FDT`（验证 `0xD00DFEED` 与大小）、`ACPI 2.0`、`SMBIOS 3`、`MemoryAttributesTable`
- `GetMemoryMap()`：按类型统计、`UEFI_FD` (`0xC6800000+4MiB`) 与 `Display_Reserved` (`0xFC800000+43MiB`) 重叠项、驻留的 `Loader*/Runtime*` 区间（定位父级 `EFISP`/`KernelBL`）、最大 `ConventionalMemory` 区间

输出会同时写到 `ConOut` 和 UTF-16 `ExitData`（KernelBL 会回显 `EFI exit data: ...`），然后立即返回（传入 `--pause` 参数时额外停留 3 秒）。

## 在 WSL2 (`Ubuntu-24.04`) 中重新构建与审计

```bash
cd /mnt/c/Users/XOS/.gemini/antigravity/scratch/honor-win-macos/hes-w00/probe
bash build.sh
python3 audit-probe.py
```

产物位于 `hes-w00/probe/out/hes-probe.efi`（已加入 `.gitignore`，不入 Git）。

## 安全上机运行步骤（当你准备进 fastboot 时）

1. 平板重启进入 Bootloader Fastboot 模式（确认屏幕/设备管理器识别 `VID_18D1&PID_D00D`）。
2. 先只跑只读状态检查确认 KernelBL 可用：
   ```powershell
   C:\platform-tools\fastboot.exe oem kblstatus
   ```
3. 启动 KernelBL 原生调试通道（仍为纯内存驻留，不改任何分区）：
   ```powershell
   C:\platform-tools\fastboot.exe oem kbladb
   ```
4. 在 `KBL_USB_DEBUG` ADB 会话中，把 `hes-probe.efi` 传到 KBL 的 RAM VFS（例如 `/hes-probe.efi`，先 `ls` 确认可写目录是内存盘而非 UFS！），再执行：
   ```text
   efi /hes-probe.efi
   ```
   （不要在首次测试时加 `--clearstart` 或 `--bootloader`，先用**同步模式**验证安全返回。）
5. 保存输出的 `EL`、`IMG base`、`GOP fb/res/stride/fmt`、`RES`/`HIT_FD`/`HIT_DP`/`CONV`，用来填掉 `hes-w00/board.toml` 里最后 4 个 `TODO_FIRST_UEFI`！
