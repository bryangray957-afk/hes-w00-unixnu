# HES-W00 从 RAM 根盘到系统卷

2026-12-15 离线复查。实机历史证据见 [D100、D104、D105 和 D129](../D60.md)。RAM 根盘已跑过 launchd 作业和全屏内核绘制。D105 部署后 sda65 unixnu 已存在，无需重新分区。此次重算本机 SHNGROOT 的 SHA-256 与历史整段回读一致，六个窗口及主机测试 24 次窗口读取通过。本次未重新读平板。

## 原厂 UFSDxe 与 D129

用 /usr/bin/python3 hes/ufs/replay_stock.py 复现。输入为本机 uefi_a.img 已提取的 UFSDxe，脚本固定模块摘要。下列地址为模块 RVA。原厂按上下文基址加 0x4000 再加 HCI 偏移寻址，D129 已从 HCI 起算。

- 0x14a88–0x14b00 这条初始化路径设置传输和任务两组队列基址高低字，检查 HCS 位 0，再启动传输队列。D129 临时换传输队列，保留旧任务队列。
- 0x14704–0x147ac 向 IS 写 5，检查传输 RUN，调用缓冲区处理函数，门铃写入前后有 dmb sy。D129 未做同样的 IS 写入。D129 提交前 IS 为 0x400，与 5 不重叠。
- 0x147b4–0x14814 首轮检查同槽门铃清零且完成通知置位才进入 0x1486c 后续检查。D129 只看门铃。D129 超时末值为 1，所以上述通知判断无法解释门铃未清。不能由该差异推断固件路径一定适用于 XNU。
- 回放覆盖 8 个提交分支与 36 个首轮轮询分支。使用合成寄存器，跳过缓冲区处理，未模拟 DMA 或硬件副作用。没有验证该启动实际经过哪个分支。

## 下一阶段验收顺序

1. 核对原厂队列分配、设备可见地址与退出固件时的交接。先确认 XNU 的控制器独占、DMA 地址与队列生命周期，再做 NOP。超时后不得复用在途缓冲区。
2. NOP 必须看到有效响应和成功状态。之后查设备、逻辑单元和块大小。只读 GPT 两端和 unixnu 容器头，与 root_samples.py 的 30 个样本逐一对照。
3. 复用 hes_reader 接入 XNU 块设备，先保留 RAM 根盘，只读验证系统卷挂载与文件读取。再验证系统卷用户态及图形服务。单独看到蓝屏或 launchd 作业不算进入桌面。

## 队列地址来源复核

运行 /usr/bin/python3 hes/ufs/replay_queues.py。以模块 RVA 记录。0x14d70 请求 0x1400 字节，0x1be64 跳到 0x7b88，0x74e8 根据 CTR_EL0 推算对齐，0x7b28 以最少 4096 对齐向上取整为两页。模拟以 64 字节作为对齐输入，替代页分配器返回值。

0x14d80 对返回地址按 1024 向上取整得到 Q。0x14d90 和 0x14d94 将 Q、Q+0x1000 分别存入两对字段。上下文 +0x4a 非零时本段立即发布两组基址，否则跳过。0x15474–0x154f4 构造槽地址对 Q+32×slot 和命令描述符地址对 Q+0x400。覆盖四种模拟基址、两条发布分支和 32 个槽索引，含跨 4 GiB 进位。没有模拟并发请求。

D119 和 D120 的任务队列均比传输队列高 0x1000，符合该布局。D129 将自身命令描述符放在新基址 +0x1000，仍用原任务队列。不同基址下的相同偏移不代表重叠。该段没有做额外地址转换，不代表 XNU 任意保留页都可用于 DMA。下一步应追踪页分配来源和 UFS 域交接，先验证设备能访问哪些页。

## 域配置与缓冲区维护

/usr/bin/python3 hes/ufs/replay_domain.py 覆盖 15 条域分支和 9 个维护分支。模拟协议已定位，替代协议调用，未执行真实映射。模块 .data 的 0x25d38 初值为 2，表示待查询。0x1de4c 路径检查已完成标记，查询 EnableUfsIOC 失败时取 0。创建域、传入配置值、附加 UFS_MEM 均成功才设完成标记。0x41d0 受 UfsSmmuConfigForOtherBootDev 控制，另一路 0x423c 也能进入同一函数。

提交路径调用的 0x1bd30 共享此配置值。值为 1 时跳过三个维护分支，0 或查询失败时模式 1、2、4 分别到 0x6f60、0x7028、0x6fc4。尚未确认实机配置、协议内部实现和交接后状态。不能据此去掉 XNU 的缓存同步。

0x7828 分配器先查复用链表。新分配分支 0x7938 先以类型参数 1、内存类型 4、两页、地址上限 0xffffffff 调用分配服务，报错再以类型参数 0 重试。0x79bc 对新区域调用属性服务，参数 2。D129 采用固定保留页和 kIOMapCopybackCache。下一项应核对固件和 XNU 实际内存属性、域配置是否一致。地址数值相同不足以证明 DMA 可见。

## 缓存范围与设备树

/usr/bin/python3 hes/ufs/replay_cache.py 使用模拟行长，拦截 DC 指令前的地址。72 组覆盖 32、64、128 字节行、非对齐边界和两种配置。模式 1 为 CIVAC，2 为 IVAC，4 为 CVAC，逐行结束后 DSB SY 和 ISB。配置 1 时跳过。提交前 0x14730、0x14744 用模式 1，完成路径 0x148b8 对命令缓冲区用模式 2。

D129 从页对齐起点以 64 字节步长对前 5120 字节执行 CIVAC。按 64 或 128 字节行计算可覆盖传输表、请求和响应，32 字节行会隔行遗漏。完成后也执行 CIVAC，和原厂不同，但 D129 门铃未清时尚未进入这一分支。未取得实机 CTR_EL0。

private/live.dtb 的 /soc/ufshc@1d84000 声明 dma-coherent、fastmap、SID 0x60。hes/ufs/test.sh 已增加 UFS 一致性声明检查。设备树不能证明固件配置或 XNU 交接时的实际映射。当前优先核对交接前后队列地址是否有设备可见映射，保留缓存同步。

## HALIOMMU 对照

/usr/bin/python3 hes/ufs/replay_hal.py 核对 UFSDxe 0x24258 与 HALIOMMU 0xb068 的协议 GUID。后者 0xb0c0 指向返回方法表的函数，表基址 0xb0d0。配置方法 +0x40 对应 0x20f0。参数 0 生成 0x000000e0，1 生成 0x0a9f00e0，其他 32 位值返回 2。附加方法 +0x10 对应 0x1738，其中 0x1a9c 取域 +0x20，经 0x22f0 写上下文的首个寄存器。模拟跳过客户端查找和银行选择，12 例中 6 例验证写值，其余验证拒绝。

D132 的 CB0.SCTLR 实测及 D129 route() 要求均与参数 1 匹配。两种值 M 位均为 0，因此这条路径不支持将超时直接归因于缺少一级页表。未实测配置键、后续重写或 DMA 可达性。下一步优先对照 NOP 的 UTRD、UPIU、链路和队列提交前态，不以猜测的映射更改硬件。

## 原厂 NOP 字节对照

运行 /usr/bin/python3 hes/ufs/replay_nop.py。回放 UFSDxe 0x1300c 到 0x14704 之前，替代清零函数，覆盖三个合成基址和四种标签计数。返回路径 0x130d0 检查响应类型 0x20。临时编译 test-native129.cpp，在模拟门铃提交处、填入模拟响应之前采样。基址统一为 0xbf510000、计数 0 时，32 字节请求相同，八个描述符字中四处不同。

| 字 | D129 | 原厂 | 含义 |
|---|---|---|---|
| DW0 | 11000000 | 21000000 | 命令类型 1 与 2 |
| DW4 | bf511000 | bf510400 | 命令区相对队列起点 +4096 与 +1024 |
| DW6 | 00800080 | 00080008 | 响应相对命令区偏移和长度分别为 512/512 与 32/32 字节 |
| DW7 | 00000000 | 00100000 | PRDT 长度均为零，偏移为 0 与 64 字节 |

原厂地址为模拟结果。不同布局不能直接混用，D129 还按固定 +512 读取响应。若继续离线对照，先隔离命令类型，随后成组验证响应位置和解析器。真实门铃超时原因未定。未修改硬件路径。

## 分离响应解析与门铃超时

运行 /usr/bin/python3 hes/ufs/replay_response.py 和 /usr/bin/python3 hes/ufs/replay_nop.py。前者回放 0x130b4 到 0x130d8 或 0x1312c，32 组组合覆盖命令类型、命令区位置、响应布局、读端布局、返回类型。外部合成完成，验证读端定位和类型分支，不模拟控制器接受请求。后者还编译执行 test-native129.cpp。模拟器改用 DW4 和 DW6 推导设备写入地址。门铃清零但响应放在错误偏移，D129 返回 6。即使 OCS 和响应都正确，门铃持续为 1 仍返回 4，不发 Query。

本地 private/ylp181cf/drivers/ufs/core/ufshcd.c 的 3279 行先准备通用头再走 NOP 分支，3144 行选类型 1。UFSDxe 类型 2 与 Linux 不同。D129 的超时不能归因于完成后解析，尚未排除硬件拒绝描述符。下次应优先定位提交前后队列状态和错误证据，避免同时替换多项参数。

## NOP 前置步骤和忙时错误

UFSDxe 的一条路径在 0x15e44 调用 0x14dfc。其初始化分支 0x151c4 请求链路启动，0x15290 发布双队列，0x152e0 等 HCS 位 0，0x15354 读取属性 0x1561 成功后才写传输 RUN。返回后 0x15e60 调用 0x134a4，包含 0x1586、0x1587 属性读取，成功才到 0x15e7c → 0xf6fc → 0xf88c → 0x1300c。D129 复用交接状态，不能从 HCS 低四位推断这些请求仍能完成。

/usr/bin/python3 hes/ufs/replay_errors.py 在模拟门铃置位下检查 32 个单比特与两个组合。原厂 IS 掩码 0x71804，出错后保存 IS、0x38–0x48 和 0xcc，回放在写回 IS 前停止。D129 原掩码 0x70884 漏 UTP_ERROR，native129.h 已改为两者并集 0x71884。保留链路丢失判断，不增加 MMIO 访问，不清状态。只改 D129 主动路径，早期历史快照预检仍用旧掩码。测试覆盖提交前拒绝、在途错误不再发 Query、不复用忙队列以及单独 0x400 放行。D129 历史末值 0x400 不命中新旧掩码，不能解释原超时。未打包或刷入。

## UIC 完成状态与完整属性序列

/usr/bin/python3 hes/ufs/replay_link.py 在固定 UFSDxe 上分别回放 0x1533c–0x15304 的 RUN 前分支与 0x134a4 的完整函数。前者先读 0x1561，后者依次读 0x1586、0x1587、0x156a、0x1520、0x1540、0x15a9、0x15a0。此前列出的三项只是前缀。两段分别进入，未模拟完整启动。后七项在上下文 +0x30 到 +0x34 保留低字节、+0x36 和 +0x38 保留低半字。模拟 0x1561 返回数据为零时仍启动 RUN，分支判断的是命令成功。

0x13168 先等 HCS 位 3，在 0x1322c 清旧 IS 0x400，再提交属性请求。新完成出现后检查结果低字节，再取数据。18 例模拟覆盖成功、各项结果错误、未就绪及无新完成。日志内层 0x13 为未就绪、0x10 为等待完成超时、0x11 为结果错误，外层按属性顺序分别为 0x23、0x70、0x75、0x77、0x78、0x7a、0x68、0x69。测试替代延时、错误日志和硬件响应，不推算真实耗时。

D129 没有发出新 UIC 请求。其 IS 0x400 仅为历史状态，HCS 就绪也不足以证明链路响应。下次诊断应区分未就绪、新完成超时、结果异常和 NOP 门铃未清。主动 UIC 请求会写控制器寄存器，需要先确认控制器交接，不能当成被动快照。

## 离线链路诊断 LinkTrace

link_trace.h 只消费观测记录，无设备接口。每笔独占且串行的请求使用新实例。observe 输入按时序采集的 HCS、IS、结果和数据，owned 由外部提供。只有就绪且观测到完成位为零后才接受 submitted。调用方在等待期限到达时调用 expire。结果保留首末 IS、末次 HCS、属性、提交状态及结果。完成后不接受迟到事件。错误和完成同时出现时保守优先报错，与原厂先看完成位有区别。未验证所有权或缺少观测时不能推断链路有效。

bash hes/ufs/test.sh 通过 40 个 C++ 测试程序和 arm64e 编译。/usr/bin/python3 hes/ufs/check_link_trace.py 以 replay_link.py 的 18 个模拟场景生成 130 个观测事件，与 C++ 分类一致。提交前的干净基线来自模拟寄存器观测，不代表原厂执行了额外读回。D129 历史单点没有提交及新完成证据，不能判定为 UIC 超时。未接入启动或实机采集。

## 交接证据检查

link_handoff.h 只接受同一控制器、同一所有权代次、序号递增的两次继承状态记录。按 D132 现场核对 HCI 签名（允许 IS 为 0 或 0x400）、唯一 CB0 路由、上下文和队列基址。外部调用方仍须在持锁采集期间生成记录、复查路由并提供有效的独占权回调。LinkHandoff 在进入和后续事件时复核回调，失效即停止。该检查不授予设备所有权，也不等于 DMA 可用。test-link-handoff.cpp 使用合成记录。

当前阻塞点是实机采集与平台独占权来源。hes/ufs/platform.h 的 exclusive 和 noOutstanding 在 hes 下只找到声明。D132 照片不能提供有效代次或持锁证据。未向 boot_a 接入或写入。下一步应从平台控制器注册、固件退出及未完成请求检查取得证据，不能用固定 true 或历史快照替代。

## 退出回调与 D129 固件边界

/usr/bin/python3 hes/ufs/replay_exit.py 校验历史 D129 包 SHA-256，按 pack-d46.sh 重建 FD 并解析外层与压缩内层共 41 项。两层未发现原厂 UFSDxe 文件 GUID 或相同 PE。不能把自建 DarwinBoot 的 ExitBootServices 当成原厂回调执行点。此核验不覆盖启动 D129 之前的上级固件。

原厂 UFSDxe 0x4a8c–0x4ab8 用退出事件组 GUID 注册 0x3c70。该回调有一次性标记，遍历八项并对非空项调用同步缓存服务。配置缓冲区与 WP 不同才调用设备模式 3，成功后尝试 H8。0x14048 路径在软件标志为 1 且传输门铃为零时请求 0x17。没有从回调自身找到两队列均已停用或向 XNU 转让所有权的证明。24 组模拟替代配置、同步及设备模式服务，停在 UIC 请求入口，不证明实机配置。

另 9 组从 H8 请求返回成功处开始回放。0x14114 在确认进入完成位之前就清软件标记。该分支等待 IS 位 0x40，超时记录 0x98，完成后确认该位并检查 HCS & 0x700，超过 0x200 记录 0x99。模拟 HCS 0x10f 通过，而同一 HCS 加 IS 0x400、没有新完成则超时。D132 的 HCS 0x10f 不能单独排除 Hibern8。下一步优先确认上级固件退出点、同次启动的链路状态及控制器归属。未调用设备。

## Hibern8 状态判定及唤醒回放

原厂 0x14344 通过 0x13168 读取 0x0041、选择器 0，成功且完整返回值为 1 才返回真。该判断也出现在初始化的 0x15138，位于链路启动之前。0x11b78 路径按 +0x4ab 选择使用反转后的结果或软件标志。读取失败也可能得到与非休眠相同的布尔值。对应本地 private/ylp181cf/drivers/ufs/host/ufs-qcom.h 的 MPHY_TX_FSM_STATE 与 TX_FSM_HIBERN8。

运行 /usr/bin/python3 hes/ufs/replay_link.py 与 /usr/bin/python3 hes/ufs/check_link_trace.py。新增 8 组 TX FSM，覆盖 0、1、2、0x101、全一以及结果异常、超时、未就绪。LinkTrace 与 LinkHandoff 的 txEvidence() 只对该属性和选择器的新成功样本区分 hibern8 与 other。other 不表示可读盘，其余情况为 unknown。跨次启动、旧完成和未交接状态均不足以判断。

运行 /usr/bin/python3 hes/ufs/replay_wake.py。0x11d94 调用时钟相关服务后进入 0x14048。+0x4a9 为 1 时跳过退出命令，否则尝试 UIC 0x18。命令失败记录 0x96，返回成功则先把标志置 1 再等待 IS 位 0x20，超时记录 0x98，HCS 掩码不通过记录 0x99。22 组模拟替代时钟和 UIC 服务，不证明实际唤醒。D129 无该属性的成功样本，不能据此认定休眠。未发设备请求。

### D121 passive UFS observations (host verified only)

Build with `HES_PASSIVE_LINK=1 HES_REV=121 HES_D114=1 /opt/homebrew/bin/python3.14 hes/display/archive.py`.
The opt-in archive stays under private/ufs-passive-work/display. The build exits before publishing to the kernel tree.
D121 takes two observations 10 seconds apart. S7 permits extra reads. Other S values skip them, so zero HCI and route fields in those rows are placeholders.
A shows HCS/IS, B transfer/task doorbells, C low transfer/task bases, D FSR/HCI mismatch, E packed route errors and change count / passive status.
E1 signature, E2 route, E3 context, E4 queue layout, E5 skipped or unstable, E6 consistent so far with ownership unconfirmed.
Only compare both passes from one boot. No E value grants permission to submit commands or proves link power state.
The earlier NOP timeout remains unresolved. Need an independent controller ownership handoff and evidence of link state before active testing.

## 连续唤醒回放与事件有效性

运行 /usr/bin/python3 hes/ufs/replay_wake.py 和 /usr/bin/python3 hes/ufs/replay_wake_uic.py。前者 22 对调用模拟 UIC 服务。后者 6 对调用运行原厂 0x13168，模拟时钟、延时、错误记录及 HCI 事件，在同一上下文中调用两次 0x11d94。

- 首轮命令超时或结果错误时软件标志仍为 0，第二轮再次尝试退出。
- 命令成功但退出事件超时或 HCS 状态异常时，软件标志已经是 1。第二轮没有新事件，仍可返回成功且无 HCI 写入。
- 假设旧 IS 0x20 在写一清除 0x400 后保留，未注入新退出事件也可得到成功。此例仅验证在该寄存器模型下的行为，无法证明上层是否已清理该位。
- wake_evidence.h 独立判别单次观察。基线取自清理旧状态之后、下发之前。跳过命令、旧完成、乱序、错误与超时均不算新退出证据。observedExit 仅说明该次退出事件符合判据，不能推断当前仍处于活动态或已可 DMA。未接入实机提交路径。
- LinkHandoff::txEvidence() 在取值时重新检查所有权。完成后失去所有权则保留历史 report，当前证据回到 unknown。

D129 的历史 IS 0x400 本身没有 0x20，不能用旧退出位解释其 NOP 超时。现有资料不能判定该次启动发生了哪条路径。

## 上层请求与状态查询复核

- replay_wake_uic.py 扩展到 12 对调用。0xe094 经 0xdd28 调用 0x11d94。0xe0e8 按返回码分支，成功后进入 0xf36c，构造 1b 00 00 00 10 00，再调用 0x12190。回放在请求入口核对六字节和控制器指针后模拟返回，前置 0x1c9dc 模拟成功。首次退出事件超时或 HCS 异常均会阻止该次请求。同一上下文第二次调用可不发新退出命令就到达请求入口。该命令是电源模式请求，不能当成块读取或门铃提交证据。
- replay_query.py 覆盖 48 组。0xddf8 对有效句柄调用 0x11b78 后返回零。模式字节 +0x4ab 为 0 或 2 时未见 UIC 写入，第三字节取软件标志。为 1 时读 TX FSM。成功读到 1 时第三字节为 0，成功读到 2、未就绪、命令超时、结果错误时均为 1。静态检查 0x2cac 到 0x2cc4 逐字节复制输出。这个接口无法独立确认唤醒成功。
- D129 未见本轮新 UIC 命令，不能把上述原厂分支直接归因于 D129。所有 replay_*.py 与 check_link_trace.py 离线回归通过。未操作设备。

## 首次 NOP 的队列复核

Backend::nop 经过 Controller::bootstrapNop，每个控制器实例仅允许从 Running 阶段尝试一次。提交前与成功完成后复核两组 64 位队列基址、运行位、门铃、错误位、独占、映射和平台就绪条件。首次提交前额外检查 32 个传输槽的全部八个字，采用本项目 prepare 布局。完成后不要求槽保持初值。超时保留映射并阻止同实例重试。

test-backend.cpp 在模拟环境中检查提交前 30 例与提交后 15 例，含正常对照、首尾槽各八个字翻转、基址高低字变化、超时及独占丢失。未实现 Platform::submitNop 或独占权来源。D129 历史路径不使用本控制器，不能据此判定超时原因。

## 首次 NOP 数据格式与完成顺序

bootstrap_nop.h 按本地 181cf 的 ufshcd.c 管理命令路径及 include/ufs/ufshci.h 构造槽 0。DW0 为 0x11000000，初始 OCS 为 15，命令区与响应区沿用 Host::prepare 布局。管理命令响应从 +512 读取。保留 PRDT 区。未将原厂 DW0 和紧凑布局混入此实现。

Platform::submitNop 已接入构造和解析。NopWindow 随平台实例存活，在外部持锁条件下核对一次请求的标识、提交、槽 0 中断、回调和返回。已过期的请求不能靠迟到回调恢复，成功结果仅可取一次。模拟测试覆盖 120 种事件排列、重复、错误标识、错误槽掩码及响应异常。

尚缺 dispatchAndWaitSlotZero 的真实平台实现，包括 IRQ 绑定、带期限的等待、DMA 发布与完成同步、控制器独占权及锁生命周期。当前仅编译和主机模拟，未链接到平板启动镜像。

## 槽 0 发送与中断交接（离线）

slot_zero.h 接替 dispatchAndWaitSlotZero 占位。按本地 181cf ufshcd.c 的单门铃分支，将独占、两组队列、映射、空门铃、完成中断使能与无残留 IS 作为提交前提。保守要求锁存 IS 恰为 1 且门铃全清。若沿用 D129 的 IS 0x400 则拒绝提交，不在这里清除。通过检查后依次执行发布屏障、复核、单次门铃、等待与中断同步、状态复核和完成屏障。5000 ms 是参考驱动的外层等待预算，实际计时仍由平台提供。

test-slot-zero.cpp 覆盖 16 组流程及 13 个寄存器变动。test-backend.cpp 新增 6 组端到端模拟，直到第二个屏障才让响应对 CPU 可见。残留中断、过期后回调、同步失败、OCS 错误及响应类型异常都停在 Nop。正常组的后续初始化使用模拟服务。

尚缺真实平台 slotCookie、waitAndDrainSlot、私有中断源注册与确认、锁及控制器归属。等待时须释放所有者锁，在同一截止期限内完成中断同步并持锁返回。未运行实机 MMIO。

## XNU 等待适配与中断来源

本地 live.dtb 的 /soc/ufshc@1d84000 为 SPI 265、INTID 297、高电平。test.sh 校验该元组。此中断和 SMMU 上下文故障中断分开处理。

SlotWait 接入 Platform 的单次提交。未绑定时无法取得请求编号，门铃不会写入。等待及处理程序同步共享同一绝对截止时间。test-slot-wait.cpp 模拟提前完成、多次唤醒、过期、错误编号与同步失败。XnuSlotWait 使用 IOLockSleepDeadline 和 IOLockWakeup，要求延迟处理线程在同一可睡眠锁下发出完成信号。硬中断不得取此锁。

python3 hes/ufs/check_xnu_wait.py 使用本地 XNU 编译参数、显式 iPhoneOS SDK 和临时输出目录，检查等待对象的引用是否在本地未剥离 XNU 中定义。仍需提供编号分配与中断同步回调、真实的 IRQ 注册和控制器所有权。未链接到启动镜像，未操作平板。

## 首个请求的 SPI 适配

上游 ArmCpu.cpp 的 spiAttachUnlocked 在注册内启用线路且保留指针。SlotIrq 的对象及工作线程上下文必须常驻。bindBootstrapIrq 仅在独占、无在途、IE 和 IS 均为零时申请 297。注册被拒绝时不屏蔽别人的线路。硬中断只屏蔽该线并触发延迟工作。takeSlotInterrupt 由线程持锁调用，接受一次请求、检查 IS 与门铃并确认完成位。SlotIds 单调分配，耗尽返回 0。编号不代表所有权。

test-slot-irq.cpp 使用替代的 ArmCpu 接口，覆盖注册失败、过早触发、重复、取消及与 SlotWait、NopWindow 联合回放。此处仅实现首次 NOP，成功后线路仍屏蔽。delivered 仅表明事件被取出，不能替代真正的 IRQ 同步。尚需工作线程入队与结束同步、后续命令线路交接以及平台独占实现。没有注册真实中断或操作平板。

## D121 UFS 只读实测候选

bash hes/build-ufs-passive.sh 沿用 D121 构建流程，临时隔离并恢复历史 D121 工作目录及成品。2026-12-15 构建产物在 private/ufs-diag.69GQYu/release，SHA-256 19842573c81d8d959d521eaa30257cea0edf98c6ef5ec0f03ea5e1bb8af09c99。历史 D121 的 cfc7992f 前缀镜像保持原样。显示 P1/P2 两次 S 与 E 码。E6 表示被动检查相符，独占仍未确认。没有接入主动 NOP、工作线程或 UFS 根卷，也没有验证自动返回 Fastboot。未刷机。

工作线程适配单独运行 python3 hes/ufs/check_worker.py 和 python3 hes/ufs/check_xnu_wait.py。线程取消后排队任务不再访问设备。仍需真实中断同步和所有权证明。

## D121 passive 19842573 实机回读

用户照片中 P1、P2 均 S7 E6，A 0000010F/00000400，B 00000000/00000000，C C2385000/C2386000，D 00000400/00000000，E 00000000/00000006。两采样点均传输 RUN 1、任务 RUN 0，门铃为零，FSR 仅格式位。E6 为 unowned，未确认独占。没有新链路事务或 DMA 证明。现有 test-passive-link.cpp 的模拟基址与此帧一致，其他未显示字段仍为模拟输入。两采样点未见变化不能证明期间无访问。D118 下部受日志覆盖，未推断第二轮结果。

## D121 passive 后的交接复核

Fastboot 复查 A 槽剩余 0 次，按既有授权恢复计数后复查为 A 槽 7 次，记录见 private/ufs-diag.69GQYu/counter.jsonl。未刷写、未重启。

Controller 在停止传输前读取本次启动的传输与任务队列地址，复核两组高低字、36 位范围、对齐和独占条件。停止后及关闭 HCE 前再次核对地址。模拟使用照片中的 C2385000/C2386000，另测 16 次地址漂移和 6 组无效地址。现场地址未写入驱动常量。此复核不能替代 Platform::exclusive 和 noOutstanding。

## 控制器归属与在途检查

controller_owner.h 接受平台在所有者锁下提供的实时记录。控制器映射、所有者、代次、固件释放、持锁或独占证据失效时，该实例永久拒绝接管。Platform::exclusive 还要求当前 DMA 域有效。noOutstanding 在两轮门铃读取前后核对传输、任务、UIC、回调和待处理中断计数。获取域之前即检查，未绑定记录时不分配上下文。test-controller-owner.cpp 为合成记录，test-provider.cpp 同时检查拒绝路径保留原有所有者。真实平台记录来源仍未绑定，D121 的 E6 不能替代。未更新实机镜像。

## D121 EXIT df42e6b5（已实测）

HES_EXIT_RECORD=1 bash hes/build-ufs-passive.sh，成功后用 python3 hes/ufs/verify_exit_image.py private/ufs-diag.KEeNfi 校验本次固件、镜像和原厂备份。成品 private/ufs-diag.KEeNfi/release/HES-W00-D121-UFS-exit-df42e6b5.img。仅使用预留区末尾 64 字节。每次退出尝试前读取 12 个字段，仅退出成功后提交记录，校验本次预留地址、启动标记、校验和及重复读取。没有控制器写操作。

P1/P2 顶栏 F1 表示收到有效记录，F0 无有效记录。D 右值高 16 位为相对退出前的变化掩码，FFFF 为不可比较。位 0–11 对应传输基址低、高，任务基址低、高，两门铃，两 RUN，HCS、IS、IE、HCE。低 16 位保留 HCI 签名差异。0 只表示两端观测相同。E6 仍不证明独占。D118 检查前 16368 个字，末尾单独验证。未接入主动 NOP 或系统卷读取。恢复 Fastboot 可能需要手动按键。

两次采样 P1、P2 均为 S7 E6 F1。A 0000010F 00000400，B 两值为零，C C2386000 C2387000，D 00000400 00000000，E 00000000 00000006。退出前与两次内核采样的 12 项一致，传输 RUN 为 1，任务 RUN 为 0，两门铃均空。无法排除采样间活动。两队列基址相对上次启动均增加 0x1000，必须按本次启动取值。D118 P1 可见 S8，下方被日志遮挡。

## D121 队列地址对照 02365513（已实测）

private/ufs-diag.VSfZnE/release/HES-W00-D121-UFS-exit-02365513.img 已通过 verify_exit_image.py 及 SHA256SUMS 复核。记录头高半字改为 514D。只对照 DarwinBoot 整理后的交接内存表，不解引用队列地址。F1 时 E 行右值从高到低为任务地址匹配类型、传输地址匹配类型、16 位链路状态。00–FB 为描述符 Type，FC 为更高类型，FD 多重匹配，FE 未命中，FF 地址或表参数无效。F0 时忽略类型。控制器地址可能经过 SMMU 转换，即使匹配也不能证明物理归属。保留 D 行变化掩码。未发送 NOP。

实测 P1/P2 均为 S7 E6 F1。C C2385000 C2386000，D 00000400 00000000，E 00000000 05050006。两处地址数值在整理后的表中均匹配 EfiRuntimeServicesCode，运行时属性未采集。本次仍不能确认地址转换或控制器独占。

## D121 原始表 faae8b1e（已实测）

private/ufs-diag.mxwGli/release 已复核。记录头 5152，取最后成功退出那轮 GetMemoryMap 后、DarwinDescribeInputs 前的类型。E 右高两字节依次任务、传输，低七位为类型（78 表示大于等于 78），最高位表示 EFI_MEMORY_RUNTIME。特殊值 FB 地址变化，FD 重叠，FE 未命中，FF 无效。F0 时忽略。此版只比对原始表和退出前的地址，不跨启动推断同一物理页。

P1/P2 均 S7 E6 F1，C C2387000 C2388000，D 00000400 00000000，E 00000000 85850006。原始表已含两个类型 05 和 EFI_MEMORY_RUNTIME 属性。不能证明物理映射或独占。D61 BASH PID 58 EXIT 0 SIG 0 RAW 0 是 kern_exit.c 的进程退出记录，未确认系统卷来源。

## D121 原始表范围 2359b52f（已实测）

private/ufs-diag.ASejA0/release 已复核。头 5350，两个队列地址高字的低四位保留，高 28 位分为页数和页偏移各 14 位。超出 36 位的地址标 FA 并报差异。S7 F1 且两门铃空时 B 行换为 R 行，P1 展示传输地址，P2 展示任务地址，左右分别为起始页号和页数，单位 4096 字节。零页数表示范围不可用。未读队列内容。

两轮 S7 E6 F1，第二行 000C1C44 00000D50，C C2384000 C2385000，D 00000400 00000000，E 00000000 85850006。R 字形缺失。原始描述符数值范围 [C1C44000,C2994000)，偏移分别 740 和 741 页。未证实 DMA 映射。A 槽计数耗尽已恢复至 7。

## D121 Block I/O 清单（9f1154ab 已实测）

private/ufs-diag.uqhdSg/release，头 424C。S7 F1 且门铃均空时 P1 R 为传输地址所在区起始页号、页数，P2 B 左低16位为总句柄数和排除启动卷后的在场非逻辑设备数（各8位），右低12位为 UFS 路径数（高8位）和未知数（低4位）。FFFF FFF 表示扫描失败或计数溢出。仅复用 D45 已有扫描结果，零路径不证明硬件缺失或控制器空闲。

P1/P2 S7 E6 F1，C C237F000 C2380000，D 00000400 00000000，E 00000000 85850006。P1 R 000C1C44 00000D50。P2 B 00000100 00000000，只有一个 Block I/O 句柄，过滤后 Other/Ufs/Unknown 均为零。启动卷、无介质和逻辑分区会被过滤，不能仅凭该结果识别唯一句柄。计数恢复至 7。

## D121 启动卷身份（1650ca41 已实测）

private/ufs-diag.aL3SPj/release 已核验。头 4944。P2 B 左值低四位十六进制依次为总句柄数（两位）、协议探测（一位，高两比特扩展 SCSI，低两比特 UFS 配置，0 未找到，1 存在，2 查询异常）、启动卷标记（一位，1 句柄相同，2 路径有效，4 RAM 盘 GUID 匹配且紧接路径结束，8 在场只读非逻辑且块长 512）。右值低三位依次 Other、Ufs、Unknown。FFFF FFF 表示清单不可用。010F 000 表示只看到符合 RAM 盘特征的启动卷，两项协议均未找到。未向控制器发送命令。

P2 B 0000010F 00000000，唯一 Block I/O 与启动卷相同，RAM 盘 GUID 和媒体属性匹配。固件未找到 UFS 配置及扩展 SCSI 直通协议。P1 R 000C1C43 00000D50，C C238D000 C238E000，E 85850006。无法由此判断 XNU 的设备节点或控制器归属。

## D121 RAM 用户态与 D146 返回（3b6f53fa 已实测）

HES_RAM_RETURN=1 HES_RAM_STATUS=1 HES_EXIT_RECORD=1 bash hes/build-ufs-passive.sh。bash hes/scripts/verify-ram-return.sh private/ufs-diag.clhW3Z 已通过。重启后 109 秒同一设备 Fastboot 查询成功，A 槽 7→6，主机仅发一次 reboot。用户已确认全程无按键，自动返回成功。P2 B 0000010F 00000000。D104 SEC 25 OK 3，BASH EXIT 0 SIG 0，DEV BLOCK 0 RAW 0 FIRST NONE。仅覆盖本次 /dev/disk[0-9]* 块节点和 /dev/rdisk[0-9]* 字符节点检查，无法据此判断物理设备是否存在。

## D121 IOKit 存储服务（未刷写）

private/ufs-diag.gw0AcY/release。保留 RAM 用户态与自动返回。倒计时开始时 P2 A 换为 S，左右两组间隔约 15 秒。每组从左到右为 IOResources、IOStorage、IOBlockStorageDevice、IOBlockStorageDriver、IOMedia、IOMediaBSDClient、IOGUIDPartitionScheme、IOHDIXController。E 表示至少 14，F 表示不可用。服务可包含子类，各项不能相加；零匹配不代表类未加载。未发 UFS 请求。

592c69ee 已实测。仅重启复测 108.9 秒回到 Fastboot，A 槽 6→4，复查 4，原因未确认。P2 S 1FFFFFFF 1FFFFFFF，F 0000000B 00000000。IOResources 为特殊匹配路径。XNU IOService::copyExistingServices 在 current 为空时不构造迭代器。F 兼容无匹配、匹配字典或迭代器创建失败、迭代失效。后续需直接遍历服务树并核对迭代有效性。

## D121 服务树遍历（208f0c48 已实测）

private/ufs-diag.4PGWUf/release。保留自动返回。倒计时期间 P2 的 S 行为递归遍历 IOService 平面的计数（沿用八类顺序，E 饱和，FFFFFFFF 失败），K 行替换 C。左右相隔约 15 秒。K 最高字节 00 成功，01 符号创建失败，02 迭代器创建失败，03 超过 4096 条，04 两次失效，05 空树。下一字节按 S 从左到右对应 bit7 到 bit0，表示遍历前类已注册。低 16 位为遍历条目数。类存在不等于服务已匹配，服务存在不等于设备可读。未执行存储 I/O。

两次 S 10000000、K 00FE001E，遍历 30 条，仅 IOResources 有实例。前七类已注册，IOHDIXController 未注册。F 0000000C 00000000。重启复测 109 秒回到 Fastboot，A 槽 6→4。

## HESUFSObserver（未刷写）

private/ufs-diag.v5DsKX/release。保留自动返回。两次被动快照符合预期才在 IOResources 下发布诊断服务，HESPassiveHCI 属性为版本、能力、HCS、IS、传输和任务 RUN。不持有控制器，不创建磁盘。倒计时期间 P2 P 左高半字为采样掩码，低半字为发布结果，右侧高低半字为前后两次名称和对象身份、属性存在性检查。预期 00030000 00010001。仅验证 IOKit 诊断服务。

b98a323b 已实测。写前 A successful=yes，6 次，设备不支持 fetch，原厂备份校验通过但未回读当前内容。写后 7 次，109.5 秒 Fastboot 回连剩 6 次。倒计时 3 秒，S 10000000 10000000，K 00FE001F 00FE001F，P 00030000 00030001。发布调用完成，首次名称查询返回空迭代器指针，15 秒后匹配同一对象且属性存在。两次遍历均 31 项，仍无存储服务实例。首次空结果原因未确定。

## UFS 资源描述符检查（未刷写）

P 行仍记录首次和延迟查询。P2 的 D 行替换原 B 行，左侧最高字节为间隔 100 ms 的重试次数（最多 10），其余为首次检查结果，右侧为约 15 秒后结果。两次预期均为 1。若名称未匹配则显示 0x10000 加查询码。发布码 8 表示资源安装失败。检查码 2/3/4 为缺少描述符、物理地址或长度不符，5/6 为属性类型或长度错误、无数据指针，0x20 加偏移为首个不同字节。只验证 IODeviceMemory 描述与 24 字节快照，不新增 MMIO 映射，不执行 DMA。保留自动返回。
镜像 private/ufs-diag.WnsdVG/release/HES-W00-D121-UFS-exit-81f13251.img 已通过离线校验。

81f13251 已刷 boot_a，写后 7 次，109.1 秒 Fastboot 回连剩 6 次。P 00030000 00030001，D 01000001 00000001，首次查询无迭代器，100 ms 后重试成功，15 秒复核通过。S 两列 10000000，K 两列 00FE001F，尚无块设备。

## 观察服务打开测试和路由报告（未刷写）

保留 P、S、K。D 左侧格式不变，右侧低 24 位仍为延迟检查结果。右侧最高字节为观察服务客户端检查，0 跳过，1 首个客户端打开、第二个被拒、关闭后空闲，2 服务缺失或已打开，3 客户端初始化失败，4 首次打开失败，5 独占检查失败，6 关闭后仍打开。两个客户端只测试观察服务，不能作为硬件所有权凭证。

倒计时 P2 E 行左右为两次被动采样，按高到低四字节记录有效路由条数、USB 匹配数、首个 USB 路由低字节、标志。标志位 0 为精确且分离的 USB、UFS 路由，位 1 为仅一条路由指向 CB0，位 2 为传输队列按页对齐且任务队列高 4096 字节并在 36 位范围内，位 3 为首个 USB 匹配项精确。未通过对应采样条件时该列为 0。即使标志为 0F 也未验证页归属、DMA 可达性或控制器交接。
离线校验通过，镜像 private/ufs-diag.CPBveE/release/HES-W00-D121-UFS-exit-18d76acb.img

18d76acb 已刷 boot_a，109.24 秒 Fastboot 回连，A 槽 7→6。D 01000001 01000001，P 00030000 00030001，S 10000000，K 00FE001F，E 两列 02000006。观察服务拒绝第二个客户端，资源检查通过。两条有效路由，仅一条指向 CB0，队列布局符合预期，未匹配 USB SID 0x40。尚无法判断 USB 隔离或 DMA 可达性。

## 第二条路由（未刷写）

private/ufs-diag.vS9D0y/release。复用已有两次采样，稳定且仅有两条有效路由时，倒计时 P2 R 行显示非槽 0 的 SMR 与 S2CR 原值，P 左值的位 8–15 是槽号，低字节为发布码。否则保留 S 行。用 python3 hes/ufs/peer_route.py 加 R 左值对照 private/running.dts 中 0x22 的候选节点。PlatformSec113 保留列表有显示相关 SID 以及条件保留的 0x60，未明确列 0x40。不能单凭匹配证明实际归属或隔离。原厂域配置回放 15 路通过，服务调用为模拟。

74f51407 重启复测，109.24 秒回连，A 槽 6→4，原因未确认。倒计时 1 秒，R 80020800 00000002，P 00030200 00030001，E 两列 02000006。槽 2 指向 CB2，设备树匹配显示 SDE 非安全上下文，未匹配 USB。

## XNU 页面分类（未刷写）

仅重启复测的 592c69ee、208f0c48、74f51407 都记录到 A 槽 6→4。回连时长相近，缺少中间计数和引导程序日志，不能由此推断执行了两次系统启动。

倒计时 P2 K 行改为两轮早期采样的页面分类，原遍历结果保留在 IOLog。每列从左到右四个字节分别对应传输队列、任务队列、EFI 描述符首页、末页。仅当两地址对应的原始 EFI 类型码都是 85、页粒度为 4 KiB、地址按页对齐且相邻、两页都落在记录的范围内，并通过原有对应轮次的一致性检查才查询。00 表示未采集。80 表示两个查询都否，81 表示 pmap_valid_page，82 表示 pmap_bootloader_page。后者在当前 ARM pmap 实现中检查管理范围外的 IO carveout。仅以总线地址数值作为候选物理地址，不映射、不访问队列内容。管理范围不能证明分配状态或 DMA 地址恒等映射，两个查询都否也不代表页可用。
离线校验通过，镜像 private/ufs-diag.19yti4/release/HES-W00-D121-UFS-exit-64a70e3b.img

64a70e3b 已刷 boot_a，108.30 秒 Fastboot 回连，A 槽写前 4，写后 7，回连 6。F 1，P1 C C238A000 C238B000。P2 K 两列 80808080，R 80020800 00000002，D 两列 01000001，P 00030200 00030001，E 两列 02000006。两个队列候选页和 EFI 范围首尾页两轮查询均为双否，不能据此确认内存可复用或 DMA 可达。

## XNU 主范围与外部页（未刷写）

private/ufs-diag.nuA1hM/release。Android iomem 的 b7400000-c3bfffff reserved 覆盖上轮两个候选页。DarwinBoot MemoryWindow.h 的外部可用类型不含 EFI 运行时代码。原始描述符与最终交接表不一定相同。ARM pa_valid 先检查主范围，再查询低地址外部范围的有效位。pmap_valid_page 还排除 arm_vm_excluded_range。
倒计时 P2 A 为主范围，B 为外部范围，均为 4 KiB 页号，右端不含。K 两轮各四字节，顺序如上。80 采样标志，01 valid_page，02 bootloader_page，04 valid_address，08 主范围内，10 外部范围内。90 表示在外部范围但没有有效位，8C 表示主范围内有效地址但被排除。仅查询元数据，不能确认物理地址与 DMA 地址相同。

c8302186 已刷 boot_a，108.34 秒回连，A 槽 6→7→6。F 9，P1 C C2383000 C2384000，P2 A 008C0004 009C0004，B 双零，K 双 80808080。4 KiB 页号对应主范围 [0x8C0004000,0x9C0004000)，外部范围为空。队列数值均低于下界，未验证 DMA 转换。

## XNU 队列内存分配复核（未刷写）

D121 自动返回路径仅在快照和资源首检通过、4 KiB 页、CAP 位 24 置位时用 Wired<XnuPages> 申请四组独立缓冲区，按 Data、Management、Transfer、Task 次序共 28 页。只核验 CPU 物理地址，不配置 DMA 或控制器。两遍地址核验后释放，不保留页供下次使用。
倒计时 P2 A 左值 0 跳过、1 通过、2 缺 64 位能力。十六进制 10/20/30/40/50 加池索引 0–3 依次为分配或页边界检查失败、物理地址失败、非管理页、重复页、复核不一致，60 为清理异常。右值高半字为通过检查页数，次字节为 4 GiB 以上页数，末字节为各池内部非连续次数。B 为已通过检查的物理页号最小和最大值（包含），非连续页不能由首尾推导连续设备地址。K 保留原厂候选页分类。
离线校验通过，镜像 private/ufs-diag.AUa8nI/release/HES-W00-D121-UFS-exit-7e376261.img

## 高地址分散页离线回归

rehearse.h 逐槽核对每个页内片段首尾地址。test-wired.cpp 在 0x900000000 以上模拟相邻虚拟页对应间隔 8192 字节的物理页。正常路径核对 28 页和 32 槽，注入管理槽第二页末字节翻译错误时仅 31 槽通过。两种路径都清理 28 页。bash hes/ufs/test.sh 的 50 项 C++ 测试、arm64e 编译与符号检查、81920 例差分和设备树检查通过。仅软件模型，不发布页表，不改变待测 7e376261 镜像。

7e376261 已刷 boot_a，109.13 秒 Fastboot 回连，A 槽 6→7→6。F 8，P2 A 00000001 001C1C00，B 008E1C19 008E1C34，K 双 80808080。28 页全部高于 4 GiB，四池内部无断点，页号跨度恰为 28 页，地址复核和清理通过。未验证 DMA。

## XNU 私有页表演练（未刷写）

保留 A 行 CPU 页自检，释放后仅在 28 页通过且观察服务客户端检查成功时，另行分配 4 页表页和 28 个缓冲页。仅在 CPU 上使用模型地址窗口，构造私有页表，检查各页及每个命令槽涉及的各个页内片段首尾，清除映射并释放内存。未安装到 SMMU，未向控制器提交命令，不能证明真实 DMA、缓存一致性或硬件归属。

倒计时 P2 B 行预期 00080001 001C201C。左高半字 0 跳过、1 根表阶段、2 队列准备阶段、3 已准备、4 计数齐全、8 全通过，低半字 1 表示 Wired 已清理。右侧高半字为核对通过页数，中间字节为核对通过槽数，末字节为清除页数。A 和 B 采用不同批次内存。
离线校验通过，镜像 private/ufs-diag.cBoP33/release/HES-W00-D121-UFS-exit-c0756ccc.img

c0756ccc 已刷 boot_a，108.26 秒回连，A 槽 6→7→6。F 0C，P2 A 00000001 001C1C01，独立分配测试 28 页均在 4 GiB 以上，池内有 1 处不连续。B 00080001 001C201C，另一批页面私有页表核对 28 页、32 槽通过，清除 28 页且清理完成。未安装硬件页表或提交 DMA。

## 9bf7dd2b 路由复查（未刷写）

private/ufs-diag.aLFGw4/release。沿用 D179 的只读检查，早期采样两次，B 行演练通过后第三次检查。倒计时 P2 K 左高半字为次数，低半字为错误位，右侧为首次统计。预期 00030000 00000202。位值 1 表示读取校验错误，2 表项变化，4 USB 命中，8 UFS 或 CB0 不符，10 槽 3 残值不符，20 首次 CB3 有活动翻译，40 槽 3 前后变化（均为十六进制）。首次异常停止追加检查。E 为末次检查开始时的槽 3 SMR/S2CR，预期 00000040 00020003。不能由此证明独占权或 DMA 可达性。50 项测试通过。

9bf7dd2b 已刷 boot_a，108.18 秒 Fastboot 回连，A 槽 6→7→6。P2 A 00000001 001C1C02，B 00080001 001C201C，K 00030000 00000202，P 00030200 00030001，E 00000040 00020003。三次路由一致，槽 3 未启用，无活动翻译指向 CB3。不能确认硬件独占或 DMA 可达性。

## 35b07b77 固件清理记录（未刷写）

private/ufs-diag.NWtUnm/release。HES_PASSIVE_RELEASE=1 HES_RAM_RETURN=1 HES_RAM_STATUS=1 HES_EXIT_RECORD=1 bash hes/build-ufs-passive.sh。单独复用 D139 记录，不接入 USB 控制路径。SEC 原有清理函数返回后记录 CB0、CB3 的调用位，通过带按位反码的 HOB 传给 DarwinBoot，再经 rel139 传到 XNU。P2 E 左预期 00013908（CB3 调用过，CB0 未调用），位 0 为 CB0，位 3 为 CB3。缺失或不合格式时左侧回退为槽 3 SMR，通常 00000040。右侧仍为 S2CR。K 行保留三次路由核验。记录只说明调用路径，不证明清理生效、固件已放弃控制器或 XNU 拥有 DMA 域。已验证链接和参数异常处理。

补充离线验证：直接抽取生成的 ArmSmmuFreeContextBank 和 ArmSmmuDisableContextBank，在内存模型回放 2048 组 TYPE、VMID 和 FSR 组合。清零 TTBR0/1 和 TCR，非零 FSR 写回，按条件改写 CBAR。没有清除 SCTLR.M 或回读确认，不能据 rel139 标志判定转换关闭。

35b07b77 已刷 boot_a，108.20 秒 Fastboot 回连，A 槽 6→7→6。P2 K 00030000 00000202，E 00013908 00020003，B 00080001 001C201C。固件对 CB3 调用了清理函数，对 CB0 未调用。三次路由采样一致。未确认 CB3 的 SCTLR.M 或硬件独占权。

## 当前启动流程的 CB3 只读复核（已实测）

沿用 HES_PASSIVE_RELEASE、HES_RAM_RETURN、HES_RAM_STATUS、HES_EXIT_RECORD 四开关。要求本轮清理记录 13908、页表演练通过、观察服务复核成功、三轮路由无变化且仅 CB0 和 CB2 有翻译路由。再次核对路由和槽 3 后复用 D138 只读双采样。未写入 SMMU 或启动 DMA。寄存器映射和读取仍可能引发总线异常，届时可能无法自动返回。

倒计时 P2 P 左高半字 0 为未满足条件，2 路由不符，3 槽 3 或引用不符，4 映射或读取异常，5 回读或路由变化，6 状态不符，8 通过。低半字为十六进制位掩码，1 为 SCTLR.M 开启，2 为 TCR 非零，4 为 FSR 有 0x600 外的置位，8 和 10 为 TTBR0 和 TTBR1 非零，20 为 CBAR 指定字段不符。阶段 6 或 8 时 P 右为 SCTLR，E 行为 CBAR 和 FSR。其余阶段 E 沿用固件记录或槽 3。历史 D138 参考 P 00080000 000000E0，E 000100FF 00000400。仅反映采样时状态，不能作为独占凭证。
离线校验通过，镜像 private/ufs-diag.20PpIU/release/HES-W00-D121-UFS-exit-a49e42d2.img

实测 a49e42d2 写入 boot_a 后自动返回 Fastboot，槽 a 剩余 6 次，unbootable=false。P2 A 00000001 001C1C00，B 00080001 001C201C，K 00030000 00000202，P 00080000 000000E0，E 000100FF 00000400。阶段 8 通过，异常掩码为零，与 D138 参考一致。未验证独占或实际 DMA。

## CB3 本地互斥与页表持有期间复核（已实测）

private/ufs-diag.icTy9O/release，沿用上轮四开关。第一次只读复核通过后，申请本地槽和 16 KiB 私有页表，在持有期间重复路由检查与 CB3 双采样，核对物理页后释放。不安装页表，不写 SMMU，不发 DMA。仅测试本地协作互斥，不能证明固件放权。
P2 P 左预期 08080000，高字节为本地结果，次字节和低半字仍为首次 CB3 阶段和标志。高字节 0 未运行，1 状态不符，2 槽忙，3 建表失败，4 归属或页地址异常，5 互斥异常，6 释放失败，8 通过，9 复采阶段或槽位不符。P 右和 E 行仍显示首次采样。

8dc4ae8e 实测 boot_a 写入成功，自动返回 Fastboot，槽 a 剩余 6 次。P2 K 00030000 00000202，P 08080000 000000E0，E 000100FF 00000400。本地互斥、页表持有期间复采及释放通过，未验证硬件独占或 DMA。

## CB3 本地测试结束后复核 UFS HCI

private/ufs-diag.sHfWf1/release，f8999633 已写入 boot_a。沿用前轮构建开关。仅在本地测试通过且保留第二轮映射时，用早期 HCI 签名及第二轮队列地址比对两次新读数。P2 P 预期 08080000 000000E0，E 预期 01390802 00000000。E 右低、高半字分别对应第一次和第二次。位 0 至 11 同 Snapshot::mismatch，12 至 15 依次对应传输队列低、高地址和任务队列低、高地址。FFFFFFFF 也可能表示地址预检失败。未执行时 E 沿用前轮含义。采样不授予控制器所有权，不写寄存器，不发 DMA。

实测 P2 K 00030000 00000202，P 08080000 000000E0，E 01390802 00000000。两次晚期采样均无差异，已自动返回 Fastboot，槽 a 剩余 6 次。

## ExitBootServices 前后 UFS HCI 复核

private/ufs-diag.kWsez1/release，149424cc 已写入 boot_a。成功退出后复读 12 个寄存器，与退出前原始值逐项比较。记录版本 4945，页对齐基址低 12 位保存差异掩码，计入校验。P2 E 预期 0139A000 00000000。左侧低 12 位按 50、54、70、74、58、78、60、80、30、20、24、34 的十六进制偏移排列。右侧沿用两次晚期复核。仅观测采样时状态，不能证明没有短暂变化、回调已清空或控制器归属。

149424cc 实测 P2 K 00030000 00000202，P 08080000 000000E0，E 0139A000 00000000。退出前后 12 项及两次晚期复核均无差异。自动返回 Fastboot，槽 a 剩余 6 次。

## UEFI UFS 主控制器协议打开记录

private/ufs-diag.bJiwv5/release，82ed73fe 已写入 boot_a。最终内存映射前查询所有 gEdkiiUfsHostControllerProtocolGuid 句柄的 OpenProtocolInformation，释放查询缓冲区，不连接控制器。记录版本 49A，P2 E 左为 0140XYYY。X 按位合并，1 表示有协议句柄，2 表示有打开记录，4 表示 BY_DRIVER、BY_CHILD_CONTROLLER 或 EXCLUSIVE，8 表示查询异常。0 仅表示未找到协议。YYY 和右侧沿用退出差异及晚期复核。不能据此认定控制器归属。

82ed73fe 实测 P2 K 00030000 00000202，P 08080000 000000E0，E 01400000 00000000。未发现标准 UFS 主控制器协议句柄，退出和晚期采样无差异。自动返回 Fastboot，槽 a 剩余 6 次。

## UEFI 已发布设备路径中的 UFS 节点

private/ufs-diag.Rmc2V4/release，42f70464 已写入 boot_a。记录版本 5B，P2 E 左为 015XYZZZ。X 位掩码 1 表示 QcomPkg 的 LU0 至 LU7 硬件厂商节点，2 表示 RPMB 厂商节点，4 表示 MSG_UFS_DP，8 表示查询或路径异常。Y 沿用主控制器协议查询，ZZZ 是退出差异，右侧是晚期复核。没有匹配节点不能证明不存在私有访问。未向 UFS 提交请求。

42f70464 实测 P2 K 00030000 00000202，P 08080000 000000E0，E 01500000 00000000。未匹配所查设备路径或主控制器协议，退出和晚期采样无差异。已自动返回 Fastboot，槽 a 剩余 6 次。

## 已加载映像的固件卷文件 GUID 比对

private/ufs-diag.zSIE5X/release，f2c5e5ec 已写入 boot_a。版本 5C 使用 64 KiB 对齐保留区地址低 16 位，低 12 位仍为退出差异，高 4 位保存映像比对。打包时核对本轮 FVMAIN.Fv.txt 的 38 个 GUID。P2 E 左为 16IXYZZZ，I 位掩码为 1 匹配清单、2 无固件卷文件节点、4 清单外 GUID、8 查询或路径错误。XYZZZ 与上一轮一致。仅反映查询时已发布的 LoadedImage 记录，不证明映像内容或控制器归属。未启动 UFS DMA。

f2c5e5ec 实测 P2 K 00030000 00000202，P 08080000 000000E0，E 16100000 00000000。已枚举映像的文件 GUID 均在 38 项清单内，无缺失路径、未知 GUID 或查询错误。退出及晚期采样无差异。自动返回 Fastboot，槽 a 剩余 6 次。

## 运行时服务入口与队列地址的数值比对

private/ufs-diag.47aKEr/release，44b35dee 已写入 boot_a。记录版本高四位 6，P2 E 左为 7RIXYZZZ。R 按位合并，1 表示至少一个 UEFI 运行时服务入口在队列数值对应的内存描述符区间内，2 表示与传输队列同页，4 表示与任务队列同页，8 表示比对条件不满足或入口缺失。IXYZZZ 和右侧沿用上一轮。仅比较 14 个入口的数值，不调用服务，不访问队列内容。未验证 IOVA 到物理地址的映射，不能从命中或未命中推断归属。

44b35dee 实测 E 71100000 00000000。运行时入口与队列数值同区间，未同页。退出及晚期采样无差异。已返回 Fastboot，槽 a 剩余 6 次。后续优先接入实际控制器交接，bindController 目前仅由测试调用。

## 一次性 NOP 入口（离线验证，未刷入）

Host::verifyNop 复用启动阶段，校验一次 NOP 后停在 NopVerified，不再执行 DeviceInit、Descriptors 和 RefClock。失败和成功均禁止同实例重试，保留已发布的缓冲区。Platform::verifyNop 接收板级操作、调度器和持锁控制器记录，在申请域前复核空闲与继承状态。实际调用方必须保证 Host、Platform、工作线程及上下文常驻。arm64e 编译检查已取消未定义 Platform 方法的豁免。

test-backend 覆盖一次性入口的成功及五种失败模拟。test-platform-nop 覆盖九种拒绝路径，若意外申请中断、分配 DMA 内存或调用板级操作则立即失败。未完成实机绑定。当前 D121 无 USB SID 0x40 路由，Provider 需要独立且已绑定的 USB 域及真实页表根。还缺少板级 BoardOps 和持锁 ControllerRecord 来源，不能用观察记录代替。设备保留 44b35dee。

## XNU 单次 NOP 工作线程接入（离线）

xnu_nop.h 的 XnuNop::runLocked 将常驻 XnuSlotWorker、XnuSlotWait 和 Platform::verifyNop 连接起来。调用者持有同一把可睡眠锁，负责提供控制器记录、真实板级操作和有期限的 IRQ 同步函数，BoardOps 的 worker 和 enqueue 留空。工作线程处理一次中断，只有请求编号匹配、回调返回、线程结束且同步函数成功时才接受结果。取消后保留对象供迟到中断使用。

python3 hes/ufs/check_worker.py 覆盖工作线程及八种组合场景。python3 hes/ufs/check_xnu_wait.py 用本地 XNU 编译参数编译两个 arm64e 对象并核对外部符号。仍缺少板级回调、IRQ 同步和独立 USB 域的真实绑定。未注册驱动，未刷入。

## XNU 单次 NOP 的中断同步（离线）

XnuBootstrap::runLocked 接收板级驱动提供的常驻 GIC Distributor 映射。SlotIrq 在中断处理期间屏蔽 INTID 297，工作线程返回后 drainSlot 复核请求编号，要求连续两轮 Group 1 可读且 Enable、Pending、Active 均为零，再复核控制器所有权、IS 和两组门铃。沿用请求截止时间，最多 4096 轮，不清除 GIC 待处理位，不解除屏蔽，不释放注册对象。超时或残留 pending 会拒绝完成。该检查不提供通用 IRQ 注销屏障。

test-irq-drain.cpp 的 12 种模拟覆盖正常、不可读、持续占用、短暂占用、过期及请求失效。56 组 C++ 测试、check_worker.py 和 check_xnu_wait.py 通过。尚未接入设备启动，仍需板级操作、控制器所有权来源、真实 USB DMA 域及有效的 GIC 映射。

## XNU 私有页表与 NOP 编解码演练（已实测）

private/ufs-diag.d1X6nA/release/HES-W00-D121-UFS-exit-521dc032.img，沿用四开关。XNU 在 28 页和 32 槽校验后调用正式 issueBootstrapNop，PrivateNop 在 CPU 私有内存检查请求并模拟响应。P2 B 预期 07080001 001C201C，高字节的位 0、1、2 依次为接受正常模拟响应、拒绝错误标签、拒绝未完成请求。未安装硬件页表、未敲门铃、无实机 NOP 或 DMA。57 组测试及差分检查通过。预检设备 canoe，解锁，槽 a 剩余 6 次，boot_a 0x6000000，已写入 boot_a。重启后照片显示 P2 B 07080001 001C201C，三项模拟测试均通过。Fastboot 已回连，槽 a 剩余 6 次，未标记启动成功。

## XNU 注册前检查 INTID 297（离线）

XnuBootstrap 将板级提供的常驻 Distributor 映射传给 Platform。绑定 SPI 前连续两轮读 Group 1、Enable、Pending、Active，遇到占用立即拒绝，不清位。随后复核独占、门铃、IE 和 IS。两次采样无法代替板级独占。test-irq-drain 增加正常及八处异常读数覆盖。test.sh、check_worker.py、check_xnu_wait.py 通过。尚未接入启动镜像，仍需板级驱动提供真实映射、控制器归属、USB DMA 域和板级操作。

## 固定 USB 映射与 UFS 物理页隔离（离线）

仅适用于 USB 所有者固定持有 4 页页表、事件页和 TRB 页的双页映射。持域锁时用 UsbPages::bind 校验域标识、已知根物理地址和全部 2048 项，构造 Platform 前设置 Registry::usbPages。所有者须保证对象与分配在整个租期有效，并串行化映射变更。每次 separatePage 仍要求 pageAvailable 通过，额外复核六页、拒绝别名；检测到页表或物理页变化后永久拒绝该实例。未设置 usbPages 的其他域沿用原提供者。尚未从实机 USB 驱动取得这些对象，不能用固件地址猜测或临时表替代。

## XNU 双私有页表隔离（已实测）

private/ufs-diag.OL2172/release/HES-W00-D121-UFS-exit-8f030ced.img，SHA256 8f030ced26cf5a92ae6bef776012a9d1ee6782181abafce6b2617b36495d2fbd。四开关构建，58 组 C++ 测试、worker、XNU 符号、verify-ram-return.sh 和历史 D121 校验通过。预检 canoe 已解锁，槽 a 剩余 6 次，boot_a 0x6000000。已写入 boot_a 并重启，Fastboot 回连，槽 a 剩余 6 次，未标记启动成功。

照片 P2 B 实测 0F080001 001C201C。高字节低三位仍为 NOP 模拟，位 3 表示 6 个私有 USB 页面均拒绝自别名，4 个 UFS 页表页和 28 个池页通过隔离检查且 USB 分配释放。07030001 表示 NOP 通过但隔离未通过。没有使用活动 USB 页表、安装硬件映射或发送真实 NOP。

## ArmCpu 只读 UFS INTID 297 采样（已实测）

private/ufs-diag.NUhNXz/release/HES-W00-D121-UFS-exit-124e7bf6.img，SHA256 124e7bf6c5e08fe48700e11b8fa360596c8d60e672a9ad0e4fbe214e3ec55f36，40902656 字节。沿用四开关。58 组测试、check_spi_observe.py、ArmCpu MMIO、worker、XNU 符号、verify-ram-return.sh 和历史 D121 校验通过。预检 canoe 解锁，槽 a 剩余 6 次，boot_a 0x6000000。已刷入 boot_a 并重启一次。照片 P2 E 71100000 A5818181，三次均未见占用。Fastboot 已回连，A 槽剩余 6 次，未标记启动成功。

仅在原有记录和控制器检查通过后采样。P2 E 右列 A5 后三字节依次为早期、晚期 HCI 复核前、复核后。每字节 80 表示读取完成，01 Group 1，02 Enable，04 Pending，08 Active，10 Edge，20 ArmCpu 已登记路由，40 采样期间登记变化。00 表示不可用。A5818181 符合三次均为 Group 1、边沿触发位为零且未见占用的预期。若 HCI 比较失败则保留差异位，不能按 SPI 解码。未注册或触发中断，未授予控制器所有权，未启用硬件 DMA。

## ArmCpu 独占中断预留（已实测）

private/ufs-diag.0S4kBq/release/HES-W00-D121-UFS-exit-471ef3e0.img，SHA256 471ef3e047d40d4c72274c980209c0d2605651d708893c3bcaa56d2af0cdd870，40902656 字节。沿用四开关，58 组测试、128 组 SPI 组合、64 轮竞争、MMIO、worker、XNU 符号、verify-ram-return.sh 和历史 D121 校验通过。预检 canoe 解锁，槽 a 剩余 6 次，boot_a 0x6000000，已写入 boot_a 并重启一次，Fastboot 回连，A 槽剩余 6 次，未标记启动成功。

ArmCpu 在注册锁下预留空闲 Group 1 电平 SPI，禁止其他上下文注册及共享。SlotIrq::bind 通过预留后才调用 attach，注册成功后保持独占到关机。当前镜像仅在晚期 HCI 复核期间预留和释放 297，不安装处理程序，不写 GIC。P2 E 实测 71100000 A7818181，A6 表示未预留，A8 表示释放失败。后三字节沿用上版。中断预留不能证明 UFS 控制器归属或 USB 域隔离，尚未发真实 NOP。

下一版合并验证。优先解决控制器交接及 DMA 域，目标在同一次启动中执行条件检查、单次真实 NOP 和成功后的只读设备查询。失败保留首个阻塞原因，禁止超时重试或复用在途缓冲区。

## ACTIVE 单次 UIC、NOP 和只读设备描述符（已刷入，NOP 超时）

HES_ACTIVE_BATCH=1 bash hes/build-ufs-passive.sh 显式启用主动实验。默认构建不启用。private/ufs-active.h4UU7H/release/HES-W00-D121-UFS-ACTIVE-a8cc18a5.img，40902656 字节，SHA256 a8cc18a526c69f7dcf371a741f8afe7702b2eb6a6a78635b29e5530dce89b6f3。上一版 471ef3e0 已复核。59 组测试通过，test-batch 覆盖 20 个场景，check_batch_nop.py 在三处基址对照原厂 NOP，SPI、worker、XNU、verify-ram-return.sh 通过。预检 canoe 已解锁，槽 a 剩余 6 次，boot_a 0x6000000。

仅使用 D121 RAM 环境。复核固件退出记录、HCI、SPI、服务打开、CB0 和两队列，先发一次 DME_GET 1561，再切换传输队列到固件保留区，轮询单槽 NOP，成功才读设备描述符并尝试恢复。没有 SCSI 介质写入。继承 CB0，未获得跨固件独占证明，未建立独立 DMA 域，假设保留页物理地址可直接作为总线地址。该假设错误可能造成内存破坏、死机或数据损坏。失败后可能保留已切换队列或在途请求直到复位，不保证自动返回。不得无提示地按被动版刷入。

UFS BATCH 行值均为十六进制。A 阶段/错误，0 前置，1 队列，2 UIC，3 切换，4 NOP，5 查询，6 恢复，8 成功。B 通道数/版本与厂商，C OCS/响应首字，P 门铃/完成通知，E IS/恢复标志。A 右列 13 为等待超时，0D 为 OCS 非零，0E 为响应头异常，20 至 26 为启动条件未满足。完整成功要求 A 8/0 和 E 右列 1。

a8cc18a5 后续离线复核。test-batch.cpp 共 30 个场景，check_batch_entry.py 使用模拟 IOService、内存映射、寄存器及缓存操作执行实际 runBatch 入口，14 个场景通过。队列地址变化由阶段 1 在第一次写入前拒绝。三处地址的 NOP 字节对照、主动版及 471ef3e0 哈希通过。本次仅增加测试，未刷入，仍不能证明实机 DMA 映射或控制器独占。

check_batch_board.py 对 live.dtb 和 running.dtb 检查 HCI、INTID、通道数、SID 及 UFS 的 IOVA 保留声明。两份文件中 [0xbd220000,0xc0000000) 内 734 个 64 KiB 候选区均在 RAM 内，与 50 个固定保留范围无交集。15 个动态节点无法静态定位。上述结果不覆盖运行时保留、固件独占或总线地址转换。未修改镜像，未刷机。

a8cc18a5 已刷 boot_a，发送、写入和重启均 OKAY。实机 A 00000004/00000013，B 00000002/00000000，C FFFFFFFF/00000000，P 00000001/00000000，E 00000400/00000000。DME_GET 1561 新完成，返回 2。阶段 4 单次 NOP 等待超时，门铃仍置位，未见完成通知。OCS 是未采样初值，未查询设备，未确认恢复原队列。约 105 秒后 Fastboot 回连，槽 a 剩余 6 次，未标记启动成功。未重试。与 D129 同样的门铃现象，原因尚未确定。

### ACTIVE-b11e9304（未刷入）

private/ufs-active.OkJCEN/release/HES-W00-D121-UFS-ACTIVE-b11e9304.img，40902656 字节，SHA-256 `b11e9304e295fed5b60b16e573b1f71fab83e879e37e435eed986098adb45fbe`。

D121 H8 在 NOP 前读取 TX FSM 0x41，仅当值为 1 时尝试一次 Hibern8 退出，确认新完成后复读。复读值 2 至 7 是实验筛选条件，不能证明链路已可用。通过后发一次 NOP，成功才查询只读描述符并尝试恢复队列。
A 左侧十六进制阶段 10/11/12 分别为初读、唤醒、复读。右侧错误 30/31/32/33/34 分别为初读失败、初值非 1、退出失败、复读失败、复读超出范围。B 左侧从高到低依次显示通道数、唤醒结果、初值、复读值。

本机通过 30 个原场景、13 个提前停止场景和 2 个延迟完成场景，另通过 14 个入口场景、三组 UFSDxe 比对和 RAM 返回检查。新镜像、基线和回退镜像校验通过。Fastboot 槽 a 剩余 6 次。未验证实机 DMA 映射和控制器独占，仍可能卡死、破坏内存或数据。

b11e9304 已刷入 boot_a。Fastboot 不支持 fetch super，随后发送、写入及重启均 OKAY。约 112 秒后回到 Fastboot，槽 a 剩余 6 次，未标记启动成功。
实机 A 00000005/0000000E，B 02030105/00000000，C 00000000/01000036，P 00000000/00000001，E 00000401/00000000。TX 1→5，NOP 已通过，Query 传输完成且 OCS=0，响应类型 36、标签 1 匹配。错误 0E 来自 p[6]、p[7]、p[8]、p[10] 至少一项非零。未确认描述符内容，未恢复原队列。本次未重试。

### ACTIVE-f7bb4dae（未刷入）

private/ufs-active.pLllXo/release/HES-W00-D121-UFS-ACTIVE-f7bb4dae.img，40902656 字节，SHA-256 `f7bb4dae674a200c290fe7c56b188d4d2b9137a06fc4722315f5fda1b05d24c5`。

D121 64 保留单次 NOP 和单次只读 Query，试读取前 64 字节。仅在返回恰好 64 字节时允许描述符总长度更大。上版错误 0E 原因未定。Query 完成后若校验失败，B 右从高到低显示 p[6]/p[7]/p[8]/p[10]，成功时仍显示版本和厂商。门铃已清且通知为 1 时，阶段 5、6、8 的 P 左显示 p[11]/p[19]/p[32]/p[33]。长度仅在传输成功、数据有效时解释。成功要求 A 8/0、E 右 1。
55 个模拟场景、14 个入口场景、三基址 NOP 比对、屏幕映射、RAM 返回和镜像校验通过。设备 canoe 已解锁，槽 a 剩余 6 次。仍有卡死及 DMA 破坏内存或数据风险。

f7bb4dae 实机已刷 boot_a，fetch super 不支持，发送、写入、重启均 OKAY。112 秒后回到 Fastboot，a 槽剩余 6 次，未标记成功。D121 64 实测 A 00000005/0000000E，B 02030105/FF000000，C 00000000/01000036，P 00000000/00000001，E 00000401/00000000。NOP 通过，Query OCS=0，p[6]=FF（GENERAL_FAILURE），无描述符，未恢复原队列。缩短请求未解决，未重刷。

### D121 F1（未刷入）

private/ufs-active.Eb1qrV/release
462de52ddece02eb38d8eee58a84ecdda80cc571f8cd62c185b5682281c0d59a  HES-W00-D121-UFS-ACTIVE-462de52d.img

NOP 后使用独立 UCD 读取 fDeviceInit（操作码 5，IDN 1），仅确认 0 时继续读 64 字节设备描述符。两次 Query 均用槽 0 标签 0，不设置标志。阶段 9 为读标志，错误 35 为标志响应异常，36 为标志仍置位且已恢复队列。P 右高字节 FF 未知、01 置位、00 清除，低 24 位为完成通知。阶段 5 为描述符，8 且无错误且 E 右为 1 表示成功。66 个模拟场景、14 个入口场景、屏幕映射及回退镜像校验通过。未验证实机，DMA 仍有卡死和数据损坏风险。

462de52d 已刷 boot_a。fetch super 不支持，发送、写入、重启均 OKAY。111 秒后 Fastboot 回连，槽 a 剩余 6 次，未标记启动成功。D121 F1 实测 A 00000005/0000000E，B 02030105/FF000000，C 00000000/00000036，P 00000000/00000001，E 00000401/00000000。NOP 和 READ FLAG 成功，fDeviceInit=0。标签 0 的 READ DESCRIPTOR 仍返回 FF，OCS=0，无描述符，未恢复原队列。未重试。

### D121 28（未刷入）

private/ufs-active.oIXD9e/release
5bd8e42845aee95edbbd92904372ada3b31074f0a3024c3b92ad523335164224  HES-W00-D121-UFS-ACTIVE-5bd8e428.img

replay_descriptor.py 从原厂 UFSDxe 0x105c4 回放首轮读取至 0x14704 前，长度 28，DW6=0008000F，DW7=00180000。check_batch_nop.py 在三个基址对比 NOP、首轮设备描述符 UTRD 与请求，唯一地址调整是保留 NOP 缓冲区，将描述符 UCD 从 +1024 移至 +2048。仍保留 F1 的只读标志检查，不执行原厂后续可选长读。66 个模拟场景和 14 个入口场景通过。显示同 F1，成功时 A 8/0、E 右 1。尚未确认能解决 FF，实机仍有卡死或 DMA 损坏数据风险。

5bd8e428 已刷 boot_a。fetch super 不支持，发送、写入和重启均 OKAY。112 秒后 Fastboot 回连，槽 a 剩余 6 次，未标记启动成功。D121 28 实测 A 00000005/0000000E，B 02030105/FF000000，C 00000000/00000036，P 00000000/00000001，E 00000401/00000000。NOP 和 READ FLAG 通过，fDeviceInit=0。按原厂首轮 28 字节和响应布局读取仍返回 FF，OCS=0，无描述符，未恢复原队列。未重试。

### D121 A1（未刷入）

private/ufs-active.bclJFU/release
4212ee9fbdb6b608af1855d3ca01946feb1db0ee010baef27a91b8015af2cc27  HES-W00-D121-UFS-ACTIVE-4212ee9f.img

本版主动改变设备运行状态。NOP 后仅一次 SET FLAG fDeviceInit，随后最多 16 次 READ FLAG，读间隔约 100 ms。清零后才读取 28 字节设备描述符。不发送用户块写命令。A 左 0A 设置、09 轮询、05 描述符、08 完成。P 右高两字节为最近标志值（FF 未知）和轮询次数。错误 35 标志响应异常，36 轮询用尽且已恢复队列，37 等待期间不再空闲。原厂 0x12a50 两种标志操作、NOP 及首轮描述符在三个基址逐字节比对通过（独立 UCD 地址重定位，标签设 0），不代表完整启动时序一致。73 个模拟场景、14 个入口场景通过。仍可能卡死或损坏数据。

4212ee9f 已刷 boot_a。fetch super 不支持，发送、写入、重启均 OKAY。112 秒后 Fastboot 回连，槽 a 剩余 6 次，未标记启动成功。D121 A1 实测 A 0000000A/0000000E，B 02030105/FF000000，C 00000000/00000036，P 00000000/FF000001，E 00000401/00000000。NOP 通过，SET FLAG fDeviceInit 传输 OCS=0，但设备响应 FF。标志值未知，轮询 0 次，未读描述符，未恢复原队列。未重试。

### D121 B2（未刷入）

private/ufs-active.KW7R3s/release
7b2d4613992008aadea005244e3d9ac618a809d885ff1d63c75790e60ed1eb9b  HES-W00-D121-UFS-ACTIVE-7b2d4613.img

去掉 SET FLAG。NOP 后 READ ATTR 02，READ FLAG 01，只有电源模式 1 且标志清零才读设备描述符。P 右四字节依次为标志、轮询次数、电源模式、完成通知。阶段 0B 为读电源模式，错误 38 表示非活动且已恢复队列，35 表示属性或标志格式不符。三基址原厂请求回放、80 个模拟场景、14 个入口场景、屏幕字段及镜像检查通过。实机仍有 DMA 损坏数据及卡死风险。

7b2d4613 已刷 boot_a。fetch super 不支持，发送、写入、重启均 OKAY。112 秒后 Fastboot 回连，槽 a 剩余 6 次，未标记启动成功。D121 B2 实测 A 0000000B/00000035，B 02030105/00000000，C 00000000/00000036，P 00000000/FF000001，E 00000401/00000000。NOP 通过，READ ATTR 02 的 OCS 和 Query 返回码均为 0，本地字段校验 35 未通过。power 尚未赋值，无法推断原始电源模式。未读取标志或描述符，未恢复原队列，未重试。

### D121 B3（未刷入）

private/ufs-active.v05sdu/release
e10b01e3c2e4f42d09c09a1ac72d5e7c582f6d93d3409d868d2971f052f9877a  HES-W00-D121-UFS-ACTIVE-e10b01e3.img

沿用 B2 只读 Query 与校验。Query 错误 0E、10、35 时 B/C/P/E 两列按线序显示 32 字节响应，P 右为 p[20..23]。A 右低 16 位错误，高 16 位的位 0 至 11 顺序对应 p[5,12,13,14,15,11,18,19,20,21,22,23] 的校验失败。check_attr_response.py 回放原厂 0x12d34 至 0x12d7c，8 组模拟值验证 p[20..23] 大端解码。4095 种异常组合、80 个既有模拟场景、14 个入口测试及屏幕映射检查通过。此版保留失败现场，未解决实机 35。仍有卡死或 DMA 数据损坏风险。

e10b01e3 已刷 boot_a，fetch super 不支持，发送、写入、重启均 OKAY。112 秒后 Fastboot 回连，槽 a 剩余 6 次，未标记启动成功。D121 B3 实测 A 0000000B/08000035，原始响应 36000000 00010000 00000000 03020000 00000000 00000033 00000000 00000000。仅 p[23] 校验失败。bCurrentPowerMode=0x33 对应 UFS-PowerDown，活动值为 0x11。原先 1..4 检查错误。未读取初始化标志或描述符，未恢复原队列。未重试。

### D121 C1（未刷入）

private/ufs-active.LGE1cG/release
32731cbb4eb04492de54a7258180121b4f1fd5c6dcd29a83a80054822eab7a4a  HES-W00-D121-UFS-ACTIVE-32731cbb.img

修正 bCurrentPowerMode 编码，仅初读 33 时向 WLUN D0 发一次 START STOP UNIT ACTIVE（UFSDxe 0xf36c，参数 1，无数据）。成功后复读，10 过渡态最多读 10 次。仅确认 11 后查初始化标志，清零后才读描述符。不执行 SET FLAG。阶段 0C 为唤醒，错误 39 为响应异常，B 右低 16 位为响应及状态，P 左为可用的 sense 摘要，E 左高字节为初始模式。正常布局 P 右倒数第二字节为最新模式。保留 B3 Query 异常布局。新增 10 个唤醒场景通过，五种命令三基址回放比对通过（UCD 地址重定位）。实机有卡死或 DMA 数据损坏风险。

C1 已刷 32731cbb。相机 private/ufs-camera/c1h.jpg 显示 A 8/0，P 1C1C5900/00011101，E 33000401/1，电源 33 到 11，成功读取描述符、恢复原队列。Fastboot 已回连。

C2 333a4473 private/ufs-active.JjwrJE 实机 private/ufs-camera/c2f.jpg。容量 076DCFFF / 1000，30 个样本全部匹配，最后 03AF1D67 / B11ADD45，原队列恢复。

C3 ace60e92 private/ufs-active.7ZoLIM/screen.jpg 实机状态 17，注册计数 16333300，连续读取 0C 次无错误。保持 SPI 和 UFS 队列至重启。OS、SystemOS、App 只读，逻辑块 512 字节，物理块 4096 字节。

C4 cd943d1d private/ufs-active.L7t6Sq/screen.jpg。APFS 加载，状态 617，注册计数 1C338700，87 次无错误读取。匹配 SystemOS 和 App。OS 本地 APSB UUID 与 profile 一致。

C5 12694517 private/ufs-active.1GhNSM/screen.jpg，状态 17，159 次物理读取。每 512 块用固定 SHA-256 验证 16 KiB 的 vroot 表，逐个验证 4 KiB 数据页。底层读无错，本次取样没有 UUID 匹配，未区分完整性错误。

C6 4de213a6 private/ufs-active.AehhNj/screen.jpg。过早调用 native_legacy_display_late_probe 使 pendingLegacyDisplay 被提前消耗，此时 IOBSD 尚未发布。实机 RAM 用户态已运行，未出现帧计数与自动重启。不要复刷此版或 private/ufs-active.cUf3eO（构建时含提前调用）。恢复原 bsd_autoconf 的 IOKitBSDInit 后触发点，位于 vfs_mountroot 之前。

C7 fa680603 private/ufs-active.4V3w6H/screen.jpg 实机 717，1E339900，10A 次读取，控制器与完整性错误均为 0。三个 UUID 均匹配有 BSD major/minor 的对应 HesWindow。修复自动重启。C6 后按既有 refresh243 流程恢复 A 槽重试计数至 7。C7 为 md0 启动，C8 切换到 HES_SYSTEM_ROOT=1，按 UUID 选择 OS。

C8 98c2f9ec 重启后等待根设备，摄像头 private/ufs-camera/c8loop3.jpg 到 c8loop4.jpg 记录到 P1 后重启。C9 b9299960 仅构建。CA 缩短三段诊断等待，保留硬件检查。B 显示 root accepted/decision，C 显示 SystemOS stage/status。

CB private/ufs-active.whPdd5/frame74.jpg 报 Image4 初始化失败。CC f6bb3b2a 提前提供启动清单。private/ufs-active.hVNbeC/frame22.jpg 与 re23.jpg 均显示 stage 8、checked 0x1E、B=1，随后黑屏并再次出现 HONOR 标志。B=1 是 hesPublish 调用前绘制的快照，未刷新前无法判定发布或挂载结果。重启测试前 A 槽重试次数从 0 恢复至 7。

CD 9c9fb11d 去掉显示探针内的同步等待，保留根 UUID 匹配。private/ufs-active.ov1mi9/frame21.jpg 至 frame23.jpg 记录 17、读取 6 至 34（十六进制）、完整性与读取错误均为 0，未见卷位图变化，frame24 黑屏。CE 缩短显示延迟，保留所有帧与硬件检查。

CE 仅构建。CF 4f93be8b 将原有定时线程移到 IOKitBSDInit，不再依赖 md0 HFS 分支。private/ufs-active.6bjCgI/frame30.jpg 实机根卷 1/1、缓存 6/0，PID 1 exec /sbin/launchd errno 45。D0 加入同版本 AppleFSCompressionTypeZlib 并在发布前加载。

D0 6ef177f5 private/ufs-active.st7n4z/frame40.jpg 越过 errno 45，出现 dyld[1] 及 fcntl。D1 e80e8c4b private/ufs-active.DVjdIn/frame26.jpg B=1F，frame59.jpg 根 1/1 缓存 6/0，dyld[1] check_np errno 13，最后可见 IN 42 92 FCNTL。D1 使用 HES_DATA_ROOT=1 HES_SYSTEM_ROOT=1 HES_ACTIVE_BATCH=1 bash hes/build-ufs-passive.sh，内核包含 offline scratch Data mount failed，kern_exec.c 在执行 PID 1 之前检查 Data。仅易失 Data。没有确认 fcntl 是否仍在进行 I/O，P 行在根挂载后没有自动更新。

D2 46719970 private/ufs-active.e8xbek/frame42.jpg 至 frame59.jpg，0x523 到 0x96E 页，19.68 秒，约 0.22 MiB/s。E 左为 PID 1 的 BSD 调用次数，右为 fcntl 子命令与空闲秒数。P 左为累计 4 KiB 读取页数（含摘要表），右为最近起始 LBA。256 次调用后不再监控。早期 90 秒无调用或读盘进展时进入 D146。

D3 feffbdd8 private/ufs-active.5LVvHT/frame37.jpg 至 frame48.jpg，0xFD7 到 0x23BC 页，12.82 秒，约 1.55 MiB/s。合并连续页，最多 32 KiB，每页核验。两组均为 PID 1 第 42 次调用期间的抽样，不是原厂跑分。

D4 317c7e4d private/ufs-active.pJxodP/frame26.jpg PA_TXGEAR、RXGEAR、ACTIVETXDATALANES、ACTIVERXDATALANES 为 05050202，PWRMODE、HSSERIES、MAXRXHSGEAR 为 110205。硬件已协商双向 G5 两通道。该版按 G4 上限判定导致继续使用 32 KiB。D5 仅构建，改为核对实际最大档位。D6 private/ufs-active.LaYaqh 仅离线校验，G5 选择 48 KiB，提交前、完成时核对全部路由，等待时核对直接相关状态，未调整硬件时钟。设备关机，未刷 D6。

D6 关机期间用 python3 hes/system/test_window_io.py 提取实际 doAsyncReadWrite 函数体，模拟 IOKit 和底层页读取，直接读取已校验的 SHNGROOT 文件。ASan/UBSan 下 816 次回调、1640 次读取通过。覆盖 3 个卷、8/12 页上限、各扇区起始偏移、摘要组边界、缓存替换、末页、数据页和摘要页损坏、部分完成及写入拒绝。此结果不能证明硬件吞吐量或桌面启动。

## D6 实机启动（2026-12-17 19:59）

目标是确认 launchd 能否通过 dyld 初始化并进入 macOS 桌面。镜像位于 private/ufs-active.LaYaqh/release，SHA-256 为 2fbc1747e5be995d6d46eca6435f55a20ad34364436f49999fc71869eb90bb97，刷前校验及三卷离线测试通过。槽 a 剩余 6 次。Fastboot 不支持 fetch super，随后 boot_a 发送、写入和重启均返回 OKAY。重启后 USB 未枚举出平板，无法据此判断启动阶段。

排查时优先比较屏幕 E、P 两行。若 E 停在 0x2A 且 P 左值仍增加，说明仍有读取活动。若出现 D146，记录错误码和最后一次调用。看到登录界面或桌面后再确认图形与输入状态。

用户实拍确认 D121 D6。A=05050202/00110205，B=1/1，C=6/0，P=00006296/03A48513，E=00000036/00610000。累计 25238 页（约 98.6 MiB，含摘要和重复读取）。PID 1 已越过第 42 次调用，进入第 54 次调用 fcntl，子命令 0x61 即 F_ADDFILESIGS_RETURN（xnu/bsd/sys/fcntl.h），此刻空闲 0 秒。底部 openat、fstat64、pread 均返回成功，先前 check_np errno 13 未阻止后续调用。尚无本次 fcntl 返回值或桌面证据。若 E 达到 256 次调用，hes/display/check118.inc 会停止刷新 P/E，不能凭静止判死机。

## D7 实机启动（2026-12-17）

D6 最后一次照片显示 PID 1 仍在推进，之后手动返回 Fastboot。D7 将运行期读请求的前 12 次连续轮询改为最多 24 次间隔 5 微秒的轮询，随后仍保留 488 次休眠等待。目的是减少短读进入毫秒休眠的机会。未改签名校验、卷内容或启动探测时序。

镜像 private/ufs-active.0XbbIS/D7-13828595.img，SHA-256 1382859522a97694ac446a650ecfc83fedcc1502355b2ab874a06b6dd89939db。set_active a 将重试次数从 0 恢复为 7，未切 B。fetch super 不受支持，boot_a 发送、写入与重启成功。待观察启动结果，尚未确认性能或桌面。

D7 实拍 P=00025235/03A8784C，E=000000A2/00610000。累计读取约 594.2 MiB，PID 1 已到第 162 次调用，当前为 F_ADDFILESIGS_RETURN，空闲 0 秒。此前 159–161 的 openat、fstat64、pread 成功。P 持续变化表示有读取活动，不代表桌面完成度。PID 1 达到 256 次调用时 P/E 将停止刷新。

## D8（2026-12-17）

private/ufs-active.leGfqd/D8.img，SHA-256 c3d72a6472f4301500c6a82f91373cc6d1651399573b0fd26d1451779d28330b。相邻、页对齐且不超过 4 页的请求可预读至本组内最多 12 页。每卷最多占用 48 KiB 预读缓存，命中时仍逐页校验。模拟测试通过，包括缓存损坏和卷尾。连续 12 次单页读取在相邻访问后可合为一次底层请求，实机收益未知。

P/E 显示延长到 PID 1 第 1900 次调用前，连续 90 秒无进展时停止刷新。根卷与缓存就绪后，仅在第 256 次调用前连续 90 秒调用数与读取数都不变才进入 D146 自动回 Fastboot 流程。倒计时中按电源键可取消。持续读盘、内核完全失去调度或硬件检查失败时不能依赖自动返回。
