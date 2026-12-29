# HES-W00 硬件证据表

供 Format 2 的 `board.toml`（目标 `macos-27.3-26C5035r`）引用。与三台近亲 iceland、baldur、wuji 的对比见
`../../analysis/sm8850p-baseline-comparison.md`。

“已证实”指 HES 自己的固件里读得到。“候选”指 overlay 里存在节点或字符串，但不能证明实际焊接了哪一颗。
`dtbo[1]` 即 `analysis/dtbs/dtbo_1_match.dtb`；`dtb_4` 即 `analysis/dtbs/vendor_boot_dtb_4.dtb`（Canoe v2）。

## 已证实（含 Milestone 2 真机只读 ADB 实证）

| 项目 | 值 | 来源 |
| --- | --- | --- |
| SoC 变体 | `CANOEP`（`soc_id=661`, `revision=2.0`, SM8850P / CanoeP v2） | 真机 `soc0`、`vendor_boot_dtb_10.dtb` |
| board-id | 实时合并 FDT `[8040, 0]`；dtbo[1] 为 `[6013, 0]` | 真机 `fdt.dtb`、dtbo[1] |
| RAM（`/proc/iomem`） | 合计 `15,956.90 MiB`（`15.58 GiB`）；最大连续高位段 `0x8c0000000 - 0xbffdfefff`（`13,310.0 MiB`） | 真机 `/proc/iomem` |
| LUN0 (`sda`) 实盘大小 | `997,097,472` (512B) = `124,637,184` (4K) 扇区；末 LBA `124,637,183` 与 GPT 主头 `backup_lba` 完全一致（差值 `0`） | 真机 `/sys/block/sda/size` |
| CPU | 8 核：`cpu@0..500` 六个，`cpu@10000`、`cpu@10100` 两个 | dtb_4 |
| GICD / GIC-ITS / GICR | `0x17000000` (`0x10000`) / `0x17040000` (`0x20000`) / `0x17080000` (`0x200000`) | 真机 `fdt.dtb` |
| PSCI / timer | `arm,psci-1.0` (`method = "smc"`) / `0x17810000` | 真机 `fdt.dtb`、dtb_4 |
| UFS / PHY | `0x1d84000` / `0x1d80000` | 真机 `fdt.dtb`、dtb_4 |
| USB | `ssusb@a600000`，`a600000.dwc3` | dtb_4、bootconfig |
| GPU / GMU / GPU SMMU | `Adreno840v2` (`gen8-2-1`, 160–1200 MHz, fw `gen80200_*`) / `0x3d00000` / `0x3d37000` / `0x3da0000` | 真机 `kgsl` / `fdt.dtb` / `/vendor/firmware` |
| 面板 | `qcom,mdss_dsi_260_494_8p4_dphy_cmd:` **`_ver_002`**（`otp_value=3`），1440x2304@60/90/120/165/185/240Hz，OLED 命令模式 | 真机 `cmdline`、`dumpsys display`、dtbo[1] |
| 显示保留区 | `0xfc800000 + 0x2b00000` | 真机 `fdt.dtb` `splash_region`、`xbl_config_a` `Display_Reserved` |
| 触控与手写笔总线 | `spi2.0` (`ac0000.qcom,qupv3_1_geni_se/a88000.spi`)，驱动 `honor_thp`，输入 `input_mt_wrapper` (`2888:2000`) 与 `honor,ts_pen` (`2888:0000`) | 真机 `i2c_input.txt` |
| 触控芯片 / GPIO | **`THESCI1500`**（`coordinate_protocol=v2`, `thp_status=0x1045`）；reset 13、irq 158、cs 43 均归属 `/soc/pinctrl@f000000`（供电 `rpmh-regulator-l14b-e0` / `l4b-e0`） | 真机 `honor_thp/touch_chip_info`、`fdt.dtb` |
| Wi-Fi | PCIe `0000:01:00.0` `vendor=0x17cb device=0x1107` (`class=0x028000`, `kiwi_v2`) | 真机 `pci`、`dmesg` |
| 音频功放 / Codec | 双路 **`fs192x`**（I2C） / **`wcd939x`**（I2C + SoundWire `e01170223`/`e01170224`） | 真机 `i2c_input.txt`、`soundwire` |
| 马达 | 双路 **`aw8693x`**，I2C `22-005a` 为右、`22-005b` 为左（`1a8c000.i2c`）；wuji 的左右地址相反 | 真机 `dmesg`、`i2c_input.txt` |
| 充电接口 | `honor_charger_adsp` + `direct_charger_{sc,hsc}_adsp` + `qcom,battery-charger`（均为 `status="ok"`，AP 直控充电节点为 `disabled`） | 真机 `dmesg`、`fdt.dtb` |
| 风扇 | `honor-fan` + `honor-fanfg`；5800–13000 RPM；PWM `pmh0101@1/pwms@eb00`（ch=3, 25 kHz），pwm 9 归属 `pmh0101@1/pinctrl@8800`，power 11 归属 `qcom,pmih010x@7/pinctrl@8800`，测速 irq 10 | 真机 `fdt.dtb`、dtbo[1] |
| DP 节点 | `/soc/qcom,dp_display@9ad2000` `status="ok"` | 真机 `fdt.dtb` |
| boot 分区 | 96 MiB，4096 字节扇区，当前槽位 `_a` | `analysis/firmware-summary.md`、真机 `getprop` |

## Gate 0：引导状态（`analysis/live-adb/fastboot_gate0.txt`）

| 项目 | 值 |
| --- | --- |
| `unlocked` | `yes` |
| `fastboot boot`（原厂 `boot_a`） | 传输成功，随后 `FAILED (remote: 'unknown command')`，即 `fastboot_boot_allowed = false` |
| `max-download-size` | `805306368` |
| `current-slot` | `a`（`successful:yes`，`retry-count:6`） |
| 槽 b | `successful:no`，`unbootable:no`，`retry-count:0` |
| `hw-revision` / `logical-block-size` | `20000` / `0x1000` |
| `secure` | `yes` |

Android 侧仍报 `flash.locked=1`、`verifiedbootstate=green`，与 `unlocked: yes` 矛盾，即“伪回锁”。

**应答者可能不是原厂 ABL。** `extracted/0_efisp.img` 不是原装荣耀镜像，而是荣耀的 `LinuxLoader` 加第三方修改：
含 `oem superunlock`、`userlock=relocked` 和 KernelBL（`oem kblstart` 等）字符串，也含上表所有变量名。
因此 `unlocked: yes` 只能算这个加载器的说法。解锁和伪回锁很可能都依赖它，**绝不擦写 `efisp`**。

## Milestone 3 Stage 1 — 真机 KernelBL UEFI 只读探针实证（`analysis/live-adb/uefi_stage1_probe.txt`）

经 `oem screenstatus`（唤醒 `KBLLAZY1`）→ `oem kblstatus` → `oem kbladb` 进入纯内存 VFS（`/` 仅含 `dev/`），同步运行无 `ConOut`、零重定位、`bti c` 入口的 `hes-probe.efi`（全部子命令均返回 `stage=5 status=0x0 cleanup=0x0 EL=1->1`，全程零写盘）：

| 项目 | 实测值 | 备注 |
| --- | --- | --- |
| UEFI 异常等级 / 计时器 | `EL=1` / `CNTFRQ_EL0=19200000` (19.2 MHz) | 与 `board.toml` `timebase-hz` 基线前提一致 |
| `ST_REV` / `FW_REV` / `VENDOR` | `0x20046` (UEFI 2.70) / `0x60261028` / `Qualcomm Technologies, I` | 供应商字符串按 24 字符截断 |
| `MIDR_EL1` / `MPIDR_EL1` | `0x512f0021` / `0x80000000` | 启动核（CPU0） |
| `SCTLR_EL1` / `TCR_EL1` / `VBAR_EL1` / `MAIR_EL1` | `0x30d0198d` / `0x480803514` / `0xc6804000` / `0xffbb4400` | `VBAR_EL1` 位于 `UEFI_FD` 内 `+0x4000` |
| 探针 `LoadedImage` / `PC` | `0xc2123000+0x9000` (`LdrCode`) / `0xc2124884` | KernelBL 动态分配，**不是** ABL `boot.img` 的 `load_base` |
| `GOP` | **`EFI_NOT_FOUND` (`0x800000000000000e`)** | Fastboot/KernelBL 当前未安装 `EFI_GRAPHICS_OUTPUT_PROTOCOL`（亦解释了首版调用 `ConOut->OutputString` 卡死） |
| `CFG_TABLES` / `FDT` | `n=8` / `FDT=notfound` | 无 `EFI_DTB_TABLE_GUID`（且未命中 ACPI20/SMBIOS3/MemAttr GUID） |
| `GetMemoryMap()` 汇总 | `n=109 dsz=48 ver=1`；`R=824M LC=4M BC=7M BD=1754M RC=520K RD=356K C=12828M` | 详细分布与驻留段见 `docs/memory-map.md` |

## Milestone 3 Stage 1.5B — 真机 DPU 遥测与 Phase 1 UEFI 点亮实证

经 `efi /hes-probe.efi dpu`（纯只读，`status=0x0`、`cleanup=0x0`、`EL=1->1`）及 `efi -cs /hes-chain.efi`（未传 `--bootloader`/`-bl`，纯内存交接至 `0xC6900000`）真机实测验证，全程零分区写入：

| 项目 | 实测值 / 结果 | 备注 |
| --- | --- | --- |
| DPU `VIG0` / `VIG1` `REC0` | `SRC_SIZE=0x090002d0` (`720×2304` 各半), `SRC_FORMAT=0x0`, `SRC0_ADDR=0xfc800000`, `SRC_YSTRIDE0=0x1680` (`5760` B = `1440×4`) | 双管线左右拼合扫描 `1440×2304` |
| DPU `CTL0` | `INTF_ACTIVE=0x2` (`INTF1`), `FETCH_ACTIVE=0x30000` (`VIG0` + `VIG1`) | 激活管线与接口确认 |
| DPU `INTF1` | `TEAR_EN=0x9`, `TEAR_AUTOREF=0x80000002` | TE 自动刷新已开启（bit 31 = 1） |
| `SimpleFbDxe` 显示 | `Honor WIN Tablet (HES-W00) UniXNU Phase 1` 菜单清晰点亮 | `0xfc800000`, `1440×2304`, stride `5760`, 32bpp `a8r8g8b8` (`PixelBlueGreenRedReserved8BitPerColor`) |
| 命令模式动态刷新 | 移动菜单光标时画面实时更新 | 证实 UEFI 阶段无需手动触发 `CTL_START` |
| `HesButtonsDxe` 按键 | 音量+ / 音量- / 电源键均可正常导航与确认 | VolUp `TLMM GPIO 101`；VolDown/Power `PMK8850 PON PPID 0x013` |
| `Restart Device` | 正常重启回 MagicOS | 全程零分区修改 |
| Phase 2 Smoke（`hes-chain-p2-smoke.efi`） | `Honor WIN Tablet (HES-W00) UniXNU Phase 2 Smoke` 菜单正常点亮并重启回 MagicOS | 验证 `Sec.c` `HES_PAYLOAD_INFO` HOB → `HesPayloadDxe` → `UNXNFAT1` 分块 LZMA 解压 → `FatDxe` → `UniXNU` 全链路纯内存可用（零写入） |

## 仍待真机或 UEFI 确认

| 项目 | 说明 |
| --- | --- |
| 原厂 `abl_a` 的命令表与真实锁状态 | `abl_a` 的字符串在 LZMA 压缩段里，尚未离线解压比对 |
| 面板子版本 | 已由真机 `cmdline` 确认为 `_ver_002`（`otp_value=3`） |
| 触控芯片内部协议 | 已证实 IC ID 为 `THESCI1500`（`coordinate_protocol=v2`）；协议实现位于 `/odm/etc/firmware/ts/libthp.so`（非开源） |
| ABL `boot.img` `load_base` | `framebuffer_base/stride/format` 已由 Stage 1.5B 实证并回填至 `board.toml`；当前仅剩 ABL `boot.img` 的 `load_base` 保留 `TODO_FIRST_UEFI`（仅在未来写入 `boot` 分区时需要，KernelBL RAM 链式启动不依赖） |

`PM7325`、`PM7350C`、`nt37801/2`、`vtdr6130` 出现在 overlay 的 QRD 通用模板中，不能当作 HES 已装配的芯片。
