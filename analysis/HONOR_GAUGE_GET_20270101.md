<!-- SPDX-License-Identifier: BSD-2-Clause-Patent -->
# 荣耀 OEM 电量只读通道候选

2027-01-01。参考用户提供仓库固定61b17e2版本的hes/daily/HesBattery.h，独立实现.117 OEM报文读取和现有SOCCP接入；没有执行参考仓库脚本。原来的24字节HesAdspBattProto是内部标准化格式，不能直接解码该532字节回复。

请求严格为20字节：owner=0x800e、type=1、GET=0x10000、property=7、size=48；不发送OEM SET、注册、电池模型、时间、充电或校准命令。回复核对532字节、末尾size=48及首个有效字=1，只消费有效区内SOC(+20)、FC(+36)、RM(+48)，不解释OEM填充。SOC范围0..10000，FC范围1000..20000 mAh并拒绝已知4000 mAh占位，RM不得超过FC；经校验的真实50%允许发布。

同一SOCCP worker在最后一次USB_ONLINE前询问OEM，保留插拔前后括号检查，并与UCSI分发共存。OEM有独立1500毫秒期限；超时后本channel epoch不重问，晚回复丢弃，只有实际CLOSE/OPEN后恢复尝试。OEM不支持本身不会触发共享channel关闭；若scalar GET随后也超时，原有关闭规则仍适用。每轮清空OEM样本，不把旧SOC带入新快照。

有效OEM SOC进入现有发布路径，电压、电流、在位与状态仍需独立有效；标量仍有占位温度时使用经检查的TSENS温度代理。充放电状态与电流矛盾等仍拒绝直接发布，不声称全套原厂遥测已恢复。OEM不可用时保留校验后的OCV降级策略。当前只能读取已启动的gauge，未实现可能必需的QBG初始化/模型提供，实机仍可能只返回占位值。

仅xnu-p3g开启hes-batt-oem=1并允许OCV降级，默认关闭；daily-check和风扇试转入口清除继承的OEM实验开关。OEM测试配置在驱动内设置本机已观察的100/100/1及负号充电单位，避免菜单增加四个参数，也避免未设置单位导致OEM路径永远拒绝发布；显式非法单位/极性继续拒绝。真实启动配置代码和菜单均参与检查，新入口1007字节、daily-check 1020字节，12项菜单检查通过。未生成EFI或启动设备。

主机验证：GCC/G++ ASan/UBSan与Clang O2均通过18项实际启动配置/Board/发布测试、原有电源/温控/GLINK回归，以及手写OEM报文和真实共享FIFO检查（分片/UCSI交错、格式/数值错误、未知property、超时/晚回复、发送背压和实际CLOSE/OPEN重新读取）。源码摘要在两次检查期间一致。未计作Clang sanitizer、真实充电、精准电量或硬件通道通过。CI已加入独立线格式/共享通道回归，完整新内核尚待构建。全部13项日用目标继续active。
