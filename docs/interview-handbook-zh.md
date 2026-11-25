# eFuseRT 简历写法、电力电子速通与面试问答手册

## 1. 简历项目描述模板（电力电子嵌入式软件方向）

### 推荐版（3 条要点，删掉原 IAP 项目后作为核心主打项目）

**基于 STM32G474 与 FreeRTOS 的直流配电保护与事务 OTA 固件（eFuseRT）** - **独立完成**　　`2025.11 - 2026.01`

**项目简介**：面向直流配电与电源管理场景，基于 **STM32G474RET6** 与全静态 **FreeRTOS** 开发 4 通道配电保护固件及配套事务型 Bootloader，统一实现 PWM 软启动、过压/欠压/定时限过流与硬件急停保护、FDCAN 遥测、RTC Tickless 低功耗及防变砖升级回滚。

1. **RTOS 实时控制与保护状态机**：采用**全静态内存分配 FreeRTOS**（禁用运行期堆），由最高优先级单写者任务独占配电状态机与 PWM 写入；通过 **ADC DMA** 采集母线电压与通道电流，实现 **20 ms PWM 斜率软启动**、OVP/UVLO 保护、50 ms 定时限过流脱扣及 **TIM1_BKIN** 硬件急停直断；异常钩子均先寄存器级拉低 PWM，故障现场持久化至 **W25Q64**。
2. **总线通信、SPI 解耦与低功耗**：通过 **FDCAN1** 周期上报状态/电压/电流遥测并接收带校验的远程控制帧；**SPI1** 以优先级继承互斥量保护，**UI 任务**通过单槽邮箱解耦局部刷新；**IWDG** 由监督任务结合长操作豁免按心跳喂狗；待机时启用 **LSE + RTC Tickless STOP** 低功耗并采用无操作超时息屏防闪烁。
3. **事务型 Bootloader 与宿主机验证**：串口采用 **DMA 循环 + IDLE/HT/TC 实时写指针排空**写入无锁 **SPSC 环**，经 **ACK/NACK + CRC16** 逐帧暂存 **W25Q64** 受保护双槽；整包 **CRC32** 与安全关断确认后，由 Bootloader 基于**双副本 WAL 日志**（32 位回卷安全序列号 + CRC32）、**Cortex-M4 向量检验**与防降级策略完成安装，试运行健康确认后转正，连续 3 次异常**自动回滚**；在 **C11（ASan/UBSan）** 宿主机完成保护状态机、W25Q64 页管理与 7 点掉电/回滚故障注入回归测试。

### 紧凑版（2 条要点，对齐原简历紧凑篇幅）

**基于 STM32G474 与 FreeRTOS 的直流配电保护与事务 OTA 固件（eFuseRT）** - **独立完成**　　`2025.11 - 2026.01`

**项目简介**：基于 **STM32G474RET6** 与全静态 **FreeRTOS** 开发 4 通道直流配电保护固件及事务型 Bootloader，实现 PWM 软启动、过压/欠压/定时限过流及硬件急停保护、FDCAN 遥测控制、RTC Tickless 低功耗与双区掉电回滚升级。

1. **实时保护、FDCAN 与低功耗**：采用全静态 **FreeRTOS** 单写者状态机，结合 **ADC DMA** 实现 **PWM 软启动**、OVP/UVLO、50 ms 定时限过流与 **TIM1_BKIN** 硬件急停直断，故障现场写入 **W25Q64**；通过 **FDCAN1** 收发遥测与控制帧，**SPI1** 以互斥量保护并与 **UI 邮箱任务**解耦；**IWDG** 按心跳与长操作豁免喂狗，待机进 **LSE + RTC Tickless STOP** 并解耦背光防闪烁。
2. **事务型 Bootloader 与宿主机验证**：**USART3 DMA + IDLE/HT/TC** 按实时写指针排空至无锁 **SPSC 环**，经 **ACK/NACK + CRC16/CRC32** 暂存 **W25Q64** 受保护双槽；安全关断后由 Bootloader 经**双副本 WAL 日志**与 **Cortex-M4 向量检验**完成安装，健康确认后转正，3 次异常自动回滚；基于 **C11（ASan/UBSan）** 完成状态机、W25Q64 与 7 点掉电/回滚测试。

---

## 2. 5 分钟吃透项目里的电力电子逻辑（零硬件压力）

1. **ADC 采电压/电流**：硬件前端把 12V 母线与大电流缩放成 `0~3.3V`，软件用 **ADC DMA** 搬运采样值并乘比例系数换成整数 `mV` / `mA` 喂给状态机。*若被追问运放/采样电阻选型，直接回答：“模拟前端采样电路属于硬件接口层，我主要负责软件侧的 DMA 采样转换、保护状态机、RTOS 调度、FDCAN 与 Bootloader。”*
2. **PWM 斜率软启动**：负载常带滤波大电容，直接 100% 导通瞬间浪涌电流很大；软件在 `20 ms` 内把 `TIM1` 占空比从 `0` 线性加到 `1000`（千分比），让供电平滑建立。
3. **定时限过流保护（50 ms）**：实际电流超过限值时启动累加器 `oc_timer_ms`；若短时毛刺很快回落就清零不误动作；只有持续超限满 `50 ms` 才立即切断所有通道并记录故障。
4. **OVP / UVLO**：母线电压高于 `15 V`（过压 OVP）或低于 `9.5 V`（欠压 UVLO）立即切断输出并锁存故障，需母线恢复正常后显式清故障。
5. **硬件急停 `TIM1_BKIN`**：急停按钮直接拉低 `PB12`，STM32 定时器硬件直接关闭 `MOE` 主输出使能，**不经过 CPU 和软件中断**，哪怕软件卡死也能毫秒/微秒内关断。

---

## 3. 12 道高频面试问答（稳妥无坑版）

### Q1：请用 90 秒介绍 eFuseRT 这个项目。
**答**：这是我基于 STM32G474 和全静态 FreeRTOS 开发的 4 通道直流配电保护与事务型 Bootloader 固件。软件上采用单写者事件驱动模型：`control_task` 独占状态机和 PWM 输出，根据 ADC DMA 采样执行 20 ms PWM 软启动、过压/欠压保护和 50 ms 定时限过流切断，并把故障现场写入 W25Q64；急停按键接在 `TIM1_BKIN` 实现硬件直断；同时用 `FDCAN1` 上报状态遥测和接收指令，在待机态配合独立 LSE 和 RTC 实现 Tickless STOP 低功耗。升级部分把原独立 Bootloader 整合进来，串口通过 DMA + IDLE/HT/TC 实时指针排空进无锁 SPSC 环，校验后暂存 W25Q64 受保护双槽，进入安全停机态后交给 Bootloader 按双副本 WAL 日志安装试运行，健康确认后转正，连续 3 次异常自动回滚。目前全部状态机、FDCAN 编解码、W25Q64 驱动和 7 点掉电/回滚均已在宿主机 C11 + ASan/UBSan 下跑通测试。

### Q2：为什么全工程禁用 FreeRTOS 动态内存分配（`configSUPPORT_DYNAMIC_ALLOCATION = 0`）？
**答**：配电与电源保护固件的所有任务、队列和互斥锁在编译期完全确定。全静态分配（`xTaskCreateStatic`、`xQueueCreateStatic`）把内存占用固定在 `.bss`，彻底消除运行期堆碎片和 `malloc` 失败风险，并保证在 `vTaskSuspendAll()` 内原子创建全部句柄后再开外设中断。

### Q3：为什么只让 `control_task` 写状态机和 PWM？发生 HardFault 怎么办？
**答**：如果多个任务直接改通道状态和定时器寄存器，很容易出现竞态。让 `control_task` 成为唯一写者，所有来自 FDCAN、保护采样和 OTA 请求的事件都进入有界队列串行处理，逻辑最清晰。发生急停或 HardFault/栈溢出/队列满时，会优先直接调用寄存器级的 `hal_board_force_all_off()` 清零 `TIM1->BDTR` 的 `MOE` 和 `CCR1..4` 关断输出，再等待看门狗复位。

### Q4：SPI 共享总线（LCD 和 W25Q64）如何防止阻塞控制任务？
**答**：第一，把屏幕刷新拆给低优先级的 `ui_task`（Prio 2），`control_task`（Prio 6）只往 1 格邮箱 `xQueueOverwrite` 写最新快照，绝不等待 SPI；第二，`ui_task` 做脏字段局部刷新，且 `SPI1` 使用带超时的 HAL 传输和 FreeRTOS 优先级继承互斥锁，避免优先级反转和总线死锁。

### Q5：UART DMA 环形缓冲区的 HT/TC/IDLE 并发竞态是怎么解决的？
**答**：如果 HT/TC 中断硬编码排空终点 `128` 和 `0`，当 IDLE 中断已经把读指针推进到 `140` 时，后到的 HT 中断往 `128` 追赶会整圈回绕灌入 240+ 字节旧数据。我在 `dma_ring_drain_step()` 里让三种中断统一读取实时 DMA 写指针（`RING_SIZE - DMA_GetDataCounter`），同时清除串口 `ORE/FE/NE` 错误标志，将新字节直接写入无锁 SPSC 环形缓冲。

### Q6：为什么串口收包用无锁 SPSC 环形缓冲，而不是逐字节 `xQueueSendFromISR`？
**答**：串口 ISR 是唯一生产者（更新 `head`），`ota_task` 是唯一消费者（更新 `tail`），天然符合单生产者单消费者（SPSC）模型。采用 2 的幂次容量 + 位掩码批量写入，比逐字节调用队列拷贝和开关临界区快得多，最后发一次 `vTaskNotifyGiveFromISR` 唤醒任务即可。

### Q7：RTC Tickless STOP 模式下要注意哪些细节？为什么不会把屏幕背光闪坏？
**答**：三个关键点：1）只在 `PDU_STATE_STANDBY` 且 `ota_active == 0` 时允许进 STOP，加热/带载运行或升级期间禁止进入；2）唤醒后主时钟会回到 HSI，必须先恢复 170 MHz PLL，再调用 `HAL_RTC_WaitForSynchro()` 同步后才能读取 RTC 计数，用真实经过时间调用 `vTaskStepTick()` 补偿内核节拍；3）把背光控制从休眠钩子拆出，改为 30 秒无操作息屏，解决 250 ms 看门狗唤醒导致的 4 Hz 闪屏。

### Q8：看门狗 `supervisor_task` 如何防止 OTA 擦除 Flash 时误复位？
**答**：`SupervisorLogic` 支持任务空闲豁免（`ota_task` 挂起等待时不强制报心跳）和有界长操作豁免（`begin_long_op(15000)`）。擦除 W25Q64 槽位前申请最多 15 秒豁免窗口，既不会误杀正常擦写，若 Flash 真死锁超时仍能兜底关断输出并停止喂狗触发 IWDG 复位。

### Q9：双副本 WAL 日志如何保证写一半掉电不丢状态？序列号回卷怎么处理？
**答**：两份 48 B 日志分别存放在两个独立 4 KiB 扇区，各自带有 `magic`、`schema` 和 `record_crc32`，每次更新交替写入非当前最新的一份。即使写新副本途中掉电将其破坏，另一份旧副本仍然完整有效。比较两份有效日志时先做无符号减法 `diff = a.sequence - b.sequence` 再看最高位，32 位序列号从 `0xFFFFFFFF` 回卷到 `0` 时依然判断正确。

### Q10：为什么擦内部 App 区前要写 `INSTALLING`，且装完要先进入 `TRIAL`？
**答**：先落盘 `INSTALLING` 遵循写前日志（WAL）原则：一旦擦写内部 App 中途掉电，重启后 Bootloader 根据 `INSTALLING` 重新从外部槽完整安装，绝不会跳入残缺 App。装完即使整区 CRC32 通过也只能先入 `TRIAL`，因为 CRC 正确不代表新程序不会死机；只有 `supervisor_task` 连续 5 秒确认系统健康才调用 `boot_engine_confirm_app()` 转正，否则连续 3 次启动失败自动回滚。

### Q11：如何保护回滚槽位不被新下载覆盖？Bootloader 跳转前做什么清理？
**答**：`boot_engine_slot_is_protected()` 锁定处于 `CONFIRMED` 或 `TRIAL` 的当前槽位，下次 OTA 只能写入另一物理隔离槽位。跳转前按顺序关闭全局中断、清零 `SysTick`、用 `NVIC->ICER`/`ICPR` 屏蔽并清除所有中断、复位 Bootloader 使用过的外设、校验 App 向量表（MSP 8 字节对齐在 SRAM 内、Reset_Handler 最低位为 1 且在 App Flash 内）、设置 `SCB->VTOR` 和 `__set_MSP()` 后跳转。

### Q12：宿主机测试测了什么？哪些必须上实板才能宣称？
**答**：宿主机开启 `gcc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined` 跑通了全部纯 C 状态机、FDCAN 编解码、W25Q64 跨页拆分/BUSY 超时、FaultLog 持久化、DMA 竞态回归以及 7 点掉电/3 次崩溃自动回滚集成测试。未接实物板前，不宣称实板 ADC 标定精度、示波器 `TIM1_BKIN` 关断时延、实际 STOP 待机电流和物理断电夹具结果。
