<!-- BUILD51_CURRENT_BEGIN -->
2027-01-01 当前覆盖：源码 b6e08ae 的检查 #117/#118、完整 #51、三份真实日志、归档/双 manifest/内核摘要及 40 个强定义全部核验。只在本机生成 #51 联合验收 EFI，默认 xnu-daily-check、1020 字节参数，风扇只读，真休眠禁用；未发送或启动。此次 BT 独立绑定和真实 FIFO UART 生命周期已编入内核，但没有实机 owner/下载/HCI 通过。Wi-Fi 仍缺实际资源接管、ITS/MSI、启动和 WMI/HTT 数据面，Stage.output 保持空。用户 #34 ZIP 是已核对历史快照，不回退覆盖新代码。参考 macOS 原生 cu.BLTH 路径已只读对照。全部 13 项目标 active；详见 BUILD_51_CI_20270101.md/json、BT_UART_LIFECYCLE_20270101.md/json、BT_NATIVE_REFERENCE_20270101.md。
<!-- BUILD51_CURRENT_END -->

<!-- SPDX-License-Identifier: BSD-2-Clause-Patent -->

<!-- STOCK_FW_20270101_BEGIN -->
当前进展（2027-01-01，覆盖下方历史时态）：#50 内核源码 aed0f6e 的完整构建、检查 #111/#112、三份实际作业日志、双 manifest/内核摘要及 37 个强符号均已核验，未生成 EFI 或实机启动。打包修复 c08e2a1 的 #113/#114 和全部注入回归已核对。用户新提供原厂 ZIP 后，已提取无线原件，依据原厂 CNSS 分支准备两套 AMSS/PHY-M3/HES-W00 BDF/BT patch 本地 addon；两包各保留原 15 项、合计 19 项，未选择芯片修订或启动。四份原厂 NVM 因启用深度睡眠被当前生产传输拒绝；另四个仅改一字节的离线常醒候选通过生产解析/setup_init，仍未选择 board-ID 或注入。真实 owner/ITS/MSI/数据面/HCI 及全部日用目标继续 active。详见 BUILD_50_CI_20270101.md/json 与 STOCK_WIRELESS_FIRMWARE_20270101.md/json。
<!-- STOCK_FW_20270101_END -->

# 无线实机资源与实现缺口

日期：2027-01-01（UTC+08:00）。本轮仅在 MagicOS 读取现有 PCI/MHI sysfs 元数据及过滤后的时钟摘要，没有切换无线开关、驱动绑定、直接 MMIO/配置空间访问或重启。数据见 STOCK_WIRELESS_RESOURCES_20270101.json。

确认端点 0000:01:00.0 为 17cb:1107、class 028000，原厂 cnss_pci 驱动，BAR0 为 40400000..405fffff，DMA mask 为 36 位。这与现有硬件常量一致。采样时端点 runtime_status=suspended、根端口 active；当前速度/宽度没有返回值，max_link_width=255 不作为有效宽度，不能据此判断链路速率或已唤醒。时钟筛选没有取得数据，不据此推断时钟开关或速率。

MHI 现有 IPCR 设备由 qcom_mhi_qrtr 驱动；ADSP_0..3 由 mhi_satellite 驱动，DIAG 和 LOOPBACK 由 mhi_uci 驱动。名称仅证明原系统枚举状态，不证明 macOS 的 MHI 事件环、通道参数或 WLFW 已可用。

| 当前源码位置 | 缺口及实际后果 |
| --- | --- |
| HesWcn7850Stage.cpp: hes_wcn_stage_bind | package/scripts/patches 只找到定义与声明，没有实际 owner 的绑定调用；staged getter 因 ownerBound=false 返回空 |
| StageContext / stageClaim | 已加入实际固定页表池、NC 表遍历、严格根地址和 MSI 专用页交接；仍需真实独占资源提供者确认流、bank、ASID、ITS/LPI 和退出恢复 |
| ArmCpu::interrupt / armcpu_lpi_attach | 已补独立 LPI 软件注册、分发与 EOI，异常编号不落入 SPI 寄存器路径；未分配或启用 ITS/LPI，睡眠配置拒绝注册，硬件生命周期仍缺 |
| stageBoot | 已接入双事件环、AMSS EE、START_CH、HELLO 和 WLFW 服务发现；仍无真实 owner 启动与硬件完成证据 |
| stageIpcrExchange | 已接入同一 DMA arena 的实际描述符、完成长度和 QMI 事务筛选，主机测试通过；端点 DMA/缓存一致性仍未实测 |
| stage.output | WMI/HTT 数据面未实现，保持空回调；即使 WLFW 握手通过也不得注册一个不能收发的 en0 |
| setUartRate / BT staging | 仍依赖真实 owner、SE5 根时钟、下载与 NVM、macOS HCI 接入 |

固件本地注入应继续保留，但仅注入 amss/m3/BDF 或蓝牙 patch/NVM 无法补齐这些缺口。2027-01-01 新增有界 MHI/IPCR 传输并接入 Stage，细节与局限见 WIRELESS_TRANSPORT_20270101.md。下一阶段仍需实际独占资源提供者、PCIe/GCC/BHI 启动、端点 DMA/缓存验证和固件要求的 WLFW 指示处理，随后才是 WMI/HTT 与真实联网。不得以返回假成功、置 link-up 或强接 macOS 网口代替该路径。

无线目标继续保留。#40 两个验收包和 #41 无线传输源码的完整编译已完成；下一步仍待用户在场的日用联合验收，以及真实无线 owner/硬件接入。未将主机测试或协议模型计作修好。

2027-01-01 后续：CPU 原先会忽略未来 LPI 的入口已在后续源码修补，软件路径与限制见 WIRELESS_LPI_20270101.md。全部24位编号和8组生产入口场景经主机验证，尚需完整 macOS 编译及硬件验收。此改动仍未创建或绑定真实无线 owner。

2027-01-01 #48后续：蓝牙patch+NVM/流式接收与WLFW内存/就绪协议已审查合入94fe7ae，31组Stage/30000组报文及源码检查#101/#102、完整macOS #48通过；三份日志、归档/双manifest/内核哈希和30个强定义已核验。尚无新EFI或实机结果，真实无线owner/数据面、蓝牙HCI、自动温控、真休眠及其他日用目标仍active。见BUILD_48_CI_20270101.md/json；此前各条“未实现/未合入”仅描述当时状态。

2027-01-01 后续源码候选：修正电量失联/过期仍保留旧百分比，以及WCN7850完整PHY窗口缺少PCS偏移。12项电量生产路径和无线协议/驱动主机回归经GCC/G++ ASan/UBSan与Clang O2通过，新增电量CI；新内核与实机结果尚待核验。详见POWER_PHY_FIX_20270101.md/json。真实无线owner/数据面、蓝牙HCI、自动温控、真休眠、精准电量和其他完整目标保持active。

2027-01-01 OEM候选：只读20字节GET与532字节回复已接入共享SOCCP，独立期限和channel超时隔离、真实50%/OCV降级、启动单位配置及18项生产发布检查通过；GCC/G++ ASan/UBSan和Clang O2均通过，12项真实菜单检查通过，xnu-p3g为1007字节。尚无该候选完整内核或实机结果，默认关闭，不属于正在构建的#49。见HONOR_GAUGE_GET_20270101.md/json，完整目标仍active。

2027-01-01 #49完整构建失败：实际XNU保护成员为chargingKey，生产代码和原测试替身均误用了isChargingKey。已修正替身并复现旧代码编译失败，再修正生产代码；18项生产启动/发布、12项菜单及OEM/原有电源回归经GCC/G++ ASan/UBSan和Clang O2重新通过。没有#49内核/EFI成功产物，下一次完整构建绑定新源码。见BUILD_49_FAILURE_20270101.md/json，全部完整目标仍active。

2027-01-01 固件打包修复：只提供Wi-Fi文件时原注入器会删掉已有GPU/触控/其他无线槽；已改为仅替换实际提供的输入。旧代码2项失败，修复后4项真实脚本/独立解压回归通过，CI已加入。没有实际无线固件注入或硬件启动；内核源码与#50的aed0f6e相同。见FIRMWARE_INJECTION_FIX_20270101.md/json。
