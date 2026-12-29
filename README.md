# UniXNU-hes-w00（Format 2 骨架）

荣耀 WIN 平板（`HES-W00` / `HES-LGRP11`，SM8850P `CANOEP` v2，16 GB + 512 GB）的 UniXNU 板级移植骨架。
目标系统：macOS 27.3（`macos-27.3-26C5035r`）。

**当前状态：硬件参数已由真机只读采集确认，但还不能构建。** DTS、UEFI 平台包和设备内核补丁都没写，
没有任何自制镜像在平板上运行过。

## 引导现状

| 项目 | 值 |
| --- | --- |
| `unlocked` | `yes`（由 fastboot 应答者报告，见 `docs/hardware-evidence.md`） |
| `fastboot_boot_allowed` | `false`，`FAILED (remote: 'unknown command')` |
| 当前槽 | `a`；槽 b 从未证明可启动 |

没有 `fastboot boot`，首次上机的办法见 `../analysis/sm8850p-baseline-comparison.md` 第 3 节。

## 参考仓库

| 仓库 | 用途 |
| --- | --- |
| `refs/UniXNU-baldur` | **主基线**：UEFI、SoC 层、内核补丁、无 `fastboot boot` 时的启动经验 |
| `refs/UniXNU-iceland` | `board.toml` 布局、macOS 27.3 单 profile、VM16K、Adreno 840v2 |
| `refs/UniXNU-wuji` | 命令模式 OLED 刷新、AW8693x 马达、GENI SPI 触控传输 |

## 目录

| 路径 | 内容 |
| --- | --- |
| `board.toml` | Format 2 板级描述，`[hardware]` 汇总已证实参数 |
| `porting.toml` | 移植记录。`schema_version` 按校验器规则保持 `1` |
| `feeds.toml` | SoC 层来源，暂借 baldur 的 `soc/sm8850` |
| `configs/hes-w00_macos_defconfig` | 首次启动的内核配置：VM16K 标志，关闭存储和 GPU |
| `configs/hes-w00_defconfig` | 已被取代的 Format 1 配置，仅供对照 |
| `patches/` | 空的设备补丁序列和待移植清单 |
| `docs/hardware-evidence.md` | 硬件证据与 Gate 0 结果 |
| `docs/memory-map.md` | UEFI 内存图与真机 RAM |
| `docs/milestone2-capture.md` | 真机只读采集步骤 |
| `scripts/make-hes-w00-adt.py` | 列出仍未决的字段 |
| `upstream.rev` | Format 1 时期锁定的上游提交，`board.toml` 不使用 |

## 约定

- `TODO_LIVE_ADB`：能从 Android 或固件取得，但尚无证据。`TODO_FIRST_UEFI`：只有自制固件跑起来才知道。
  不要用别的 SM8850 设备的数值顶替。
- 不提交专有固件、镜像、序列号或 ECID。

检查移植记录（在上一级目录执行）：

```sh
python refs/UniXNU/scripts/porting-record.py check --device hes-w00
```

## 安全红线

- 不刷写、不擦除 `efisp`。它是 PE 程序，不是 FAT32 ESP，解锁状态很可能依赖它。
- 首次验证成功前不动 `boot_a`。
- 不碰 `vbmeta`、`xbl*`、`abl`、`uefi`、`hyp`、`tz`、`devcfg`。lafa 曾因同时刷两个槽的 vbmeta 掉进 9008。
- 自制 UEFI 不得包含 `UFSDxe`、`SdccDxe`。上机前必须通过与 lafa `tools/audit-fd.py` 等效的检查。
- `set_active b` 会切换整条固件链，不只是 `boot` 分区。

## 下一步

1. 用 `unixnu` 驱动在 Linux 上解析本目录，修掉它拒绝的字段。
2. 从 baldur 移植 UEFI 平台包，并把 `audit-fd.py` 改到 HES 路径。
3. 完成分析文档第 3 节的离线检查，再选首次上机的路径。
