<!-- SPDX-License-Identifier: BSD-2-Clause-Patent -->
# 用户指定荣耀 WIN Pad 参考仓库的源码对照

2027-01-01。参考来源为 xiangyongjun/UniXNU-Honor-Win-Pad，本次固定61b17e2c09f606c6107d07dff7f511e248f6ce3f。当前开发内核源码为94fe7ae，触控在场重测使用独立的#47、9e6c13d。配套JSON保存已读23份源文件的摘要；原文快照仅留在忽略目录build/reference/review-61b17e2。没有执行该仓库的构建、设备或部署脚本，也没有将其整套板级设置导入生产代码。以下是兼容性判断，不是对其全部实现或实机声明的验收。

| 方向 | 已核对的参考源码 | 与当前工程的关系和接续方式 |
| --- | --- | --- |
| Wi-Fi硬件与网络 | hes/daily/build.py、ath12k.py、net_port.py | 参考方案生成Iceland硬件层，并使用Sheng Ath12kWifi及网络接口。当前已有有界MHI/WLFW和固定页表软件路径，真实资源提供者与WMI/HTT数据面仍缺；应逐层适配提供者和数据面，不能仅导入其UI或强设链路就绪。外部Sheng/Iceland源未在本轮获取或构建。 |
| DMA与共享资源 | hes/daily/HesDma.h、HesRoutes.h、HesSmmuGuard.h；hes/ufs/canoe_its.h | 参考方案显式检查DarwinBoot保留/空闲清单，统一序列化流表变更。其WLAN物理区为0xb0000000起的128MiB，ServiceRoutes使用CB80的外设bypass模型；当前固定翻译页表、保留区和启动封装不同。可借用同一资源提供者与有界交接原则，不能直接替换地址、bank、ITS的设备号或目标CPU。UFS ITS用例不能当作PCIe WLAN MSI的现成实现。 |
| 蓝牙运行时 | hes/daily/HesBtUart.inc、HesBtLive.inc、HesBtHealth.h、HesBtEarly.inc、bluetooth.py | 参考源码覆盖有界UART发送、持续接收、按会话命令信用及真实控制器回复统计，并接入客体系统服务。当前#48只补齐patch/NVM和有界H4接收；下一层应实现hes_wcn_bt_stage.lifecycle的真实UART/时钟提供者，再接系统HCI/TTY。单靠预先发布服务或注入固件不等于控制器可用。 |
| 原厂电量 | hes/daily/HesBattery.h、HesBattery.inc | 参考源码标注.117版本，区分BATTMGR与荣耀OEM请求，532字节OEM回复包含16字节前缀、512字节数据区和末尾长度。当前HesAdspBattProto是内部标准化的24字节测量记录，ABI不同。后续要先对照本机固件证据适配请求/回复、单位、完整快照和失效处理，再接真实GLINK；不能把OEM回复直接喂给现有24字节解析器。参考中的占位容量过滤和不携带旧字段的策略值得移植。 |
| 触控晚期故障 | hes/package/HesTouchBoard.cpp、HesTouchStage.h、HesTouchPath.h、HesSeDma.h | 参考把阶段、循环/SPI/帧计数及HID发送开始/结束分开，有助于区分工作线程、总线与HID阻塞。当前已有stage、frames/bad/bus/hid与drain/wait/reset信息，优先取得故障时状态并比较计数。参考SeDma成功路径没有当前#47这套明确的主引擎收尾及双reset门控，不能覆盖已验证的DMA生命周期修复；其实际外部SPI依赖本轮未构建核验。 |
| 风扇与系统电源 | hes/daily/HesFan.h、HesSystemPower.h、HesSystemPower.inc | 参考包含按子类型规划PWM、读回检查、限时采样及PSCI系统重启/关机选择。这些是后续对照入口。系统重启/关机钩子不是CPU_SUSPEND恢复、真休眠或自动温控的通过证据；本轮未启用任何参考硬件写路径。 |

当前下一阶段的顺序：先收集#47持续触控反馈；无线从共享硬件资源管理及真实UART生命周期接入，电量另做本机协议字段对照。新增源码必须沿用当前RAM-only、保留efisp、寄存器禁写和DMA失败保留资源的约束。当前#48构建成功只证明当前分支产物一致性，不验证参考仓库或新增硬件能力。
