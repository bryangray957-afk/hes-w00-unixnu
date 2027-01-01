<!-- SPDX-License-Identifier: BSD-2-Clause-Patent -->
# #51 独立受限风扇候选（未实机启动）

2027-01-01。复用 #51 内核 b6e08aebb396ae255df516310fd084a545eccbb9，打包源码 f10f7ba660105b6a0cdb7b24e8bda6fc80c2cdb4 相对内核提交仅有证据文档变化。EFI 为 hes-chain-stage4c2-v51-fan-trial.efi，53480448 字节，SHA256 b0e711f192a796a5738355d70a46d099d88ed8ce7e396c786c47db8fbbfb4248。188 块及全部嵌入输入独立解压核对，ARM64 EFI 审计通过；与 daily-check 的内核、ADT/vroot/trustcache/GPU addon/scratch 摘要完全相同。额外核验五个风扇 prepare/apply/stop/gate 接口均为最终内核文本段非弱强定义，不覆盖原 40 符号记录。

默认 xnu-f3，994 ASCII 字节参数；hes-fan=3、hes-fan-test-pct=30、CDC=2。USB Host、睡眠动作、无线、OEM 电量与其他实验默认关闭，ADT 仍保留 sleep-disabled=1。生产模式为电源任务开始约 60 秒后固定 30% 的一次试转，运行窗口 5000 ms、备用关闭期限 7000 ms；温度/硬件身份/传输/备用线程前置检查不通过则拒绝，不自动重试，不接自动温控曲线。软件期限和主机故障测试不等于硬件断电保证，仍需在场观察及串口日志核对真实转动与停止。

此包只在本地准备。当前单次 #51 daily-check 启动授权不包含此包；若要启动，需用户另行明确授权一次 RAM 重启和主动风扇试转。没有主动驱动风扇、设备传输或分区写入。未将此候选计作 xnu-f2 自动温控成功，也没有改动正在验收的 daily-check 包。全部 13 项目标继续 active。
