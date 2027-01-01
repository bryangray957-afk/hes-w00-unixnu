# HES 日用 XNU 补丁

板级配置只加载 [series](series)。在 XNU `ac9718fb1af618d5ce8678d0dc6e8a58f252216f` 上应用 172 份架构、SoC 和系统补丁后，日用队列从 123 份合并到 24 份。合并前后均变更 59 个文件，所得 Git 树为 `a907e26f31ef14c13c4f789b21eb7a13c16c375f`。这是合并时的对照值。

现在直接维护 `series` 中的补丁。基础部分按启动、系统服务、内存和桌面运行阶段合并。单项回放要用的调度、UPL、写入、看门狗、启动菜单、DMA、点击和蓝牙补丁保留了原始边界。合并基线以 `hes-daily-safety.patch` 结束。

完整开发目录另有 `series-20270101` 记录合并前的顺序，`series-d243` 单列 8 个诊断探针，`series-retired` 单列已停用的 mkdir 插桩。只有日用队列进入桌面构建副本。源码检查拒绝重复路径、未归类补丁、指向其他目录的链接和混入日用队列的退役探针。无需在历史补丁重复修改新功能。


在带归档的完整开发目录中，用对应构建的 `xnu-inputs.json` 做[独立复核](../../tests/xnu-series.py)。运行 `python3.14 -B hes/tests/xnu-series.py 路径/xnu-inputs.json`。脚本核对构建清单中的 SHA-256，在临时 Git 仓库内重放共同的 172 份补丁，然后分别应用旧队列和现行队列的前 24 项。全程不写源仓库的索引、对象和工作树。F5YoQz 的合并基线与上文一致，增加第 25 项后的树为 `18ee2b12baf61739be85ba9cd5767c3ba3a9524f`。

第 26 项 `hes-device-identity.patch` 仅给带有精确 HES 标记的桌面提供 `hw.model`，并按字面发布已绑定设备的 16 位编号。根节点的兼容型号、平台 UUID、主板和 `hw.product` 保留系统配置。没有本机配对记录时不写序列号。

YGn1MX 的 198 份输入独立重放后得到 `61146c4829c4415f24a7d231b6096baf4e5bff57`。相对第 25 项仅修改 `bsd/kern/kern_mib.c` 和 `iokit/Kernel/IOPlatformExpert.cpp`。

第 27 项 `hes-early-serial.patch` 在平台首次发布 UUID 时同步处理绑定编号。只接受 HES-W00 标记和长度、字符、终止符均正确的本机数据。[启动验证](../../tests/identity-boot.py)覆盖先发布 UUID、稍后发布、无绑定及冲突。第 28 项 `hes-peripheral-events.patch` 让外设诊断使用已有的独立队列，记录编号字段是否匹配，不记录编号原文。[队列验证](../../scripts/test-hes-priority.py)覆盖大量显示和内存事件与外设消息同时出现的情况。

在同一上游基线上，前 27 项回放的 Git 树为 `68ed05168639406e85fea632690d2982f9e3dd03`，前 28 项为 `535435bde1dd1f58827b80058d7a171e4b0e04ca`。这两项独立于 24 项合并基线。
