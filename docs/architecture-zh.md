# eFuseRT 系统架构与精简设计说明

## 1. 架构设计原则：聚焦核心、清晰可控

本仓库面向**电力电子嵌入式软件**岗位，去除繁琐的模拟比较器/复杂热积分/汇编崩溃尸检等低性价比模块，聚焦嵌入式软件工程师最核心的 **4 条主线**：

1. **全静态 FreeRTOS 单写者控制与硬件刹车**：
   - `control_task`（Prio 6）独占 `PduController`，统一驱动 4 路 PWM 斜率软启动（20 ms）、母线过压（OVP > 15 V）/ 欠压（UVLO < 9.5 V）保护、以及过流定时限（连续超限 50 ms）脱扣；
   - 急停开关直连 `TIM1_BKIN`（`PB12`）实现不经 CPU 的硬件级输出关断；HardFault/栈溢出/断言钩子均先调用 `hal_board_force_all_off()` 清零 `TIM1->BDTR` 的 `MOE` 与 `CCR1..4`。
2. **FDCAN 工业/车载总线遥测与控制**：
   - 周期通过 `FDCAN1` 发送 `0x101` 状态遥测帧（状态、故障码、通道掩码、母线电压、总电流）；
   - 接收带 XOR 校验的 `0x201` 远程指令帧（整机开关、单通道开关、清故障）。
3. **RTC Tickless STOP 低功耗与共享 SPI 解耦**：
   - 仅在 `PDU_STATE_STANDBY` 且无 OTA 会话时允许进入 `STOP` 模式，依靠独立 `LSE`（`PC14/PC15`）驱动 `RTC WUT` 唤醒并调用 `HAL_RTC_WaitForSynchro()` 补偿内核 tick；
   - LCD 背光改为 30 s 无操作息屏，彻底避免看门狗唤醒导致的背光闪烁；`ui_task`（Prio 2）通过 1 格邮箱 `xQueueOverwrite` 接收快照并局部刷屏，绝不阻塞控制任务。
4. **双副本 WAL 事务型 Bootloader 与故障日志**：
   - `USART3` 采用环形 DMA + IDLE/HT/TC **统一实时写指针排空**写入无锁 `SPSC` 环，经 `ACK/NACK + CRC16` 校验后写入 `W25Q64` 受保护双槽；
   - 整包 `CRC32`、Cortex-M4 向量合法性及版本防降级校验通过后，先进入 `PDU_STATE_OTA_HOLD` 确认全通道关断，再由 Bootloader 经双副本 WAL 日志安装至 `TRIAL` 态；`supervisor_task` 确认运行健康后转正，连续 3 次启动失败自动回滚。
   - 每次保护脱扣自动将故障码、通道号、当时电压与电流写入 `W25Q64` `0x080000` 故障日志扇区（带 CRC32）。
