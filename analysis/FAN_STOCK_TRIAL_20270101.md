<!-- SPDX-License-Identifier: BSD-2-Clause-Patent -->
# 原厂风扇限时实验与动态写入核对

2027-01-01 04:25（UTC+08:00），用户明确回复“允许这次 5 秒原厂风扇实验”。这一次实验已经执行并完成恢复，不重复执行。后续离线分析和 GitHub 构建不需要让平板离开 MagicOS。

仅通过原厂 fan_target_rpm 接口请求 7000，主流程约 5 秒后写 0，另有 7 秒备用关闭和退出清理。没有直接写 PMIC、刷分区、重启、读 fan_speed_rpm 或运行负载。原厂闭环工作仍可能使用 FG IRQ。7000 是请求值，本次没有取得实测转速。

[完整脱敏记录](live-adb/root_fan_write_trial_authorized_20270101_042500.txt) SHA-256：75928e96ac2b513b48074f1fdb8727f00c4250b0e2071a1198916336acb54828。

独立 trace instance 使用 mono 时钟，限定三个 regmap 的既知 PWM/GPIO 窗口及 pwmchip1.3，不改已有全局追踪器。8 个 CPU 缓冲共 278/278 条事件，每个 overrun、commit overrun、dropped events、read events 均为 0，各 CPU entries 合计相符。52 次硬件写开始/完成成对，48 条单寄存器写请求、4 次两字节 bulk 传输符合预期，未见过滤范围内额外写入。其他硬件活动不在限定追踪结论范围。

| 状态 | target / 软件 PWM | EB43 / EB46 稳定读回 | GPIO9 source / 供电 source |
| --- | --- | --- | --- |
| before | 0 / 0% | 00 / 00 | 02 / 00 |
| on_1s | 7000 / 29% | 00 / 80 | 82 / 80 |
| on_3s | 7000 / 30% | 00 / 80 | 82 / 80 |
| after_stop | 0 / 0% | 00 / 00 | 02 / 00 |

三个 PWM apply 的 period 均为 40000 ns，duty 分别为 11600、12000、0 ns，enabled 为 1、1、0，err 均为 0。起止 apply 的 mono 时间为 2476.955075 / 2482.562815，差值 **5.607740 秒**；快照读取增加了主流程开销，不能记为精确 5.000 秒。7 秒备用路径未触发。

启停 GPIO 请求先供电后 PWM GPIO，都写 VIN、pull、drive、0x43、mode、0x4A=0、source、enable；中间调速不写 GPIO。这为此前模块控制流推断增加了动态证据。

每次 PWM 更新先读 EB43=00，再请求 20；完成控制及同步后读 EB43=20，再请求 00。原厂模块 lpg_apply 末尾 0x1B28..0x1B4C 的清位已核对，稳定快照的 00 并非置位失败。EB46 请求 A4/24，稳定读回为 80/00；不推断具体硬件原因。

运行时在 EB46 前后均有 EB44 起始、长度 2 的连续写传输。bulk 事件没有数据负载；随后快照的计数 18/19 与 29/30% 量化一致，但不是捕获到 bulk 的原始数据字节。停机保留计数 19 正常。

恢复及清理均成功：target=0、软件 PWM=0、EB46=00、EB43=00、GPIO9 source=02、供电 source=00；独立实例已删除，全局未留 debugfs 挂载。STOPPED 只描述寄存器状态，不证明机械转子瞬时停止。

离线工具 scripts/analyze-hes-fan-trace.py 拒绝预检、缺失快照、失败退出/恢复、trace 丢失/计数不符、错误写值/顺序/长度及异常 PWM apply，不触碰设备。[JSON](FAN_STOCK_TRIAL_20270101.json)为自动核验结果。时钟/追踪分析共 12 个测试在 Windows/WSL 通过。

本次证据不等同于外部波形测量或 macOS 主动控制验证。用户后续已授权 GitHub 提交和 macOS 构建；平板继续留在荣耀系统，真机主动输出保护保留。
