<!-- SPDX-License-Identifier: BSD-2-Clause-Patent -->
# #49 构建失败与修正

2027-01-01。源码9b43ac09c0b01b7d299f6a2d5ab70a4d5c0df5e5的检查#107/#108成功且两份日志已核验，但完整macOS #49（53137680618，attempt 1）失败。归档日志已按GitHub大小和摘要核对，直接失败点为HesPowerBattery.cpp:67引用不存在的IOPMPowerSource保护成员isChargingKey；该XNU头文件实际声明chargingKey。

原主机IOKit替身也错误声明了isChargingKey，因而12项电量和相关绿色主机结果漏检了真实内核API编译错误。已先把替身改成chargingKey，确认未修复生产源码时实际编译失败，再修正生产代码。新18项启动配置/Board/发布测试、独立OEM共享FIFO测试、原有电源回归及12项菜单检查，经GCC/G++ ASan/UBSan和Clang O2重新通过；完整新内核仍需另行构建。

#49没有内核成功产物、EFI或设备启动，不得运行record_build49.py生成成功报告，不重跑原源码的同一次任务。原观察器64006已按失败exit 1收回。下一次完整构建必须绑定修正后的新源码。独立OEM候选cc278ca也包含旧成员名，因此不能用其主机检查代替该修正或内核编译。

平板继续保持#47 macOS；本轮没有设备操作、分区写入或风扇试验。触控仅有用户短时正常反馈，#40根因和长期稳定性未确认。自动温控、真休眠、充电/PD、精准电量、真实Wi-Fi/蓝牙和其他完整目标继续active。
