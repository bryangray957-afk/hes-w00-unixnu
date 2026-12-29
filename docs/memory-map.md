# HES-W00 UEFI 内存图（离线实证）

来源：`extracted/1_xbl_config_a.img`，偏移 168200 起的 `memorymap` 节点（`qcom,uefimem`），用 `od` 手工解码。
`analysis/uefi/uefi_a_raw_uefiplat_0.cfg` 只含报错字符串，不是这张表。

> 这是固件里的静态配置，不是真机 RAM 容量，也不是 ABL 的实际加载地址。
> RAM 容量已由真机 `/proc/iomem` 补上（见文末）。加载地址仍为 `TODO_FIRST_UEFI`。

| 名称 | 基址 | 大小 |
| --- | --- | --- |
| NOMAP | `0x80000000` | `0x01960000` |
| RSRV0 | `0x81960000` | `0x000A0000` |
| XBL_DT | `0x81A00000` | `0x00060000` |
| AOP | `0x81C00000` | `0x000A0000` |
| UEFI_Log | `0x81CE4000` | `0x00010000` |
| SMEM | `0x81D00000` | `0x00200000` |
| PDP_NS | `0x81F00000` | `0x00100000` |
| PvmFw | `0x824A0000` | `0x00100000` |
| PIL_Reserved | `0x8AA00000` | `0x1D300000` |
| Display_Demura | `0xA7D00000` | `0x02C80000` |
| DBI_Dump | `0xAA980000` | `0x05770000` |
| DXE_Heap | `0xB00F0000` | `0x131A0000` |
| HLOS1 | `0xC4800000` | `0x02000000` |
| **UEFI_FD** | **`0xC6800000`** | **`0x00400000`** |
| UEFI_FD_Reserved | `0xC6C00000` | `0x00200000` |
| CPU_Vectors | `0xC6E00000` | `0x00001000` |
| Info_Blk | `0xC6E01000` | `0x00001000` |
| MMU_PageTables | `0xC6E02000` | `0x00003000` |
| Log_Buffer | `0xC6E05000` | `0x00008000` |
| UEFI_Stack | `0xC6E0D000` | `0x00040000` |
| SEC_Heap | `0xC6E4D000` | `0x0008C000` |
| Sched_Heap | `0xC6ED9000` | `0x00400000` |
| FV_Region | `0xC72D9000` | `0x00400000` |
| UEFI_RESV | `0xC76D9000` | `0x00127000` |
| Kernel | `0xC7800000` | `0x10000000` |
| XBL_Ramdump | `0xD7800000` | `0x001C0000` |
| Global_SYNC | `0xD7A00000` | `0x00200000` |
| **Display_Reserved** | **`0xFC800000`** | **`0x02B00000`** |
| Rainbow_Reserved | `0xFF300000` | `0x00400000` |
| BootFail_Reserved | `0xFF700000` | `0x00100000` |

## 使用时注意

- **FD 位置是移植选择，不是硬件差异（更正旧版说法）。** baldur 的原厂 `UEFI_FD` 同样是 `0xC6800000 + 0x400000`
  （`refs/UniXNU-baldur/firmware/Configs/baldur.toml:8`），只是自制 FD 放在其中的 `0xC6900000 + 0x300000`，
  前 1 MiB 标为 `FD_Reserved`（`MemoryMapLib.c:30-31`）。这个位置也完整落在 HES 的区域内。
  `board.toml`、`firmware/Configs/hes-w00.toml`、`BootShim` 和 `MemoryMapLib` 现已统一使用 `0xC6900000 + 0x300000`
  （保留前 1 MiB `FD_Reserved` 以保护父级 `VBAR_EL1=0xc6804000`），并已通过 Stage 1.5B 真机纯内存启动验收。
  `fd_base`、`fd_size`、BootShim 和 `MemoryMapLib` 如需调整必须同时改。
- `Kernel` 区与 lafa 的 `load_base` 同址，但 fairlady 的 `docs/history/run38-boot-chain-audit.md` 记录了把 payload 放到这里后进入 900E，故不预填。
- 写 `MemoryMapLib` 时，要把 DTB 的 `reserved-memory` 与本表合并。以下三项只在 DTB 里、不在本表：
  - `hypervisor_extended_heap_region` `0xC3DD0000 + 0xA30000`
  - `tz_merged_region` `0xD8000000 + 0x800000`
  - `lcp_dare_region` `0x880000000 + 0x6000000`
- `BootFail` 大小两处不一致：本表 1 MiB，DTB `bootfail_mem` 只有 `0x800`。按较大者保留。
- 合并后用 lafa 的 `scripts/check-reserved-regions.py` 同款方法核对。

## Milestone 2 真机实测补录（`/proc/iomem` System RAM）

合计 **`15,956.90 MiB`（`15.58 GiB`）**，最大连续高位内存段适合分配给 XNU 主内存窗口：
- 低位主要段：`0x82800000 - 0x9957ffff`（`365.5 MiB`）、`0xa9d80000 - 0xc3dcffff`（`416.31 MiB`）、`0xc4800000 - 0xd77fffff`（`304.0 MiB`）、`0xdb2a0000 - 0xff2fffff`（`576.38 MiB`）
- 高位段：`0x880000000 - 0x8af6fcfff`（`758.99 MiB`）、`0x8b0000000 - 0x8b84fffff`（`133.0 MiB`）、`0x8b8700000 - 0x8ba4fffff`（`30.0 MiB`）
- **最大连续高位段：`0x8c0000000 - 0xbffdfefff`（`13,310.0 MiB` ≈ `13.00 GiB`）**

该段结束于 `0xBFFDFF000`，比 `0xC00000000` 少 `0x201000`。DTS 和 `MemoryMapLib` 用 `0x33FDFF000`，不要照抄 baldur 的 `0x340000000`。

详细全部 20 段 System RAM 与 `reserved-memory` 节点见 `analysis/milestone2-live-report.md` 与 `hes-w00/board.toml`。

## Milestone 3 Stage 1 — KernelBL `GetMemoryMap()` 真机实测

来源：`analysis/live-adb/uefi_stage1_probe.txt`（`n=109`，`dsz=48`，`ver=1`，`EL=1->1`，`status=0`）。

- **汇总**：`Rsvd=824M`、`LdrCode=4M`、`BSCode=7M`、`BSData=1754M`、`RTCode=520K`、`RTData=356K`、`Conv=12828M`
- **关键静态区重叠（`OVLP`）**：
  - `FD:BD:0xc6800000+0x601000`：`UEFI_FD` (`0xC6800000+0x400000`)、`UEFI_FD_Reserved` (`0xC6C00000+0x200000`) 与 `CPU_Vectors` (`0xC6E00000+0x1000`) 整段为 `EfiBootServicesData`（且 `VBAR_EL1=0xc6804000` 位于其内）。
  - `DP:R:0xfc800000+0x3000000`：标为 `EfiReservedMemoryType`（`48 MiB`，覆盖 `Display_Reserved` `0x2B00000` + `Rainbow_Reserved` `0x400000` + 额外 `0x100000`）。
- **父级 EFISP / KernelBL 与运行时驻留段（`Rtot=12`）**：
  - `LdrCode`: `0xb8980000+0x261000`、`0xbd278000+0x1ec000`、`0xc2123000+0x9000`（最后一条为本次 `hes-probe.efi` 自身加载区）
  - `RTCode`: `0xbd95f000+0x21000`、`0xbdb17000+0x19000`、`0xbef6f000+0xf000`、`0xc207a000+0x9000`、`0xc211a000+0x8000`、`0xc25dc000+0x28000`
  - `RTData`: `0xc2604000+0x50000`、`0xc6e01000+0x1000`（`Info_Blk`）、`0xc6e05000+0x8000`（`Log_Buffer`）
- **Top 6 `EfiConventionalMemory`**：
  - `0x8c0000000+0x2e0000000` (`11,776 MiB`，注意在 UEFI 下结束于 `0xBA0000000`，小于 Android `/proc/iomem` 的 `0x8c0000000+0x33fdff000`；差异段位于 UEFI 映射/保留策略内，Stage 1.5 需再复核）
  - `0x880000000+0x2f6fd000` (`758 MiB`)
  - `0x8b0000000+0x8500000` (`133 MiB`)
  - `0xb00f0000+0x59e6000` (`89 MiB`)
  - `0xc4800000+0x2000000` (`32 MiB`)
  - `0x8b8700000+0x1e00000` (`30 MiB`)
