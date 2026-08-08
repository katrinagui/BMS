# FreeRTOS 首版移植审查记录

## 1. 审查范围

- 原始工程：`BMS_F407_BQ/`，只读。
- RTOS 工程：`BMS_F407_BQ_RTOS/`。
- Kernel：FreeRTOS Kernel V11.3.0 正式发布版。
- 编译器：ARMCC 5.06 update 5 build 528。
- 端口：`portable/RVDS/ARM_CM4F`。

复制前，原工程排除内部 `.git` 和 `OBJ` 后共有 243 个文件，聚合 SHA-256 为：

```text
D78364980E61F8463B7464A94E9450FF748EA49180335D6F3ABBAC2F22331276
```

## 2. 已实现内容

1. 新增 `USER/main_rtos.c`，保留复制来的 `USER/main.c` 作为裸机行为对照，Keil 只编译 RTOS 入口。
2. 创建五个静态任务：控制、SOC、通信、健康和 AI；Idle Task 静态内存由 Kernel 提供。
3. BQ76920、保护、MOS 和均衡只由控制任务访问。
4. `CC_READY` 成功读取并清除后，控制任务才发布带唯一序号的 CC 样本；SOC 通过静态队列逐样本积分。
5. 串口命令通过静态控制队列交给控制任务；人工 CHG/DSG 命令进入 MANUAL 模式，已有保护标志时拒绝“开”命令，保护动作仍可关断 MOS。
6. USART1/USART2 RX 改为 ISR 单写、通信任务单读的 128 字节环形缓冲，避免原单字节槽覆盖。
7. 任务日志进入固定长度的静态 TX 队列；通信任务只在 DMA 空闲时启动一次发送，DMA 完成中断通知通信任务继续取队列，控制和 AI 任务不在线路发送期间阻塞。
8. SysTick 只归 FreeRTOS；新增 DWT 微秒延时，任务级毫秒延时使用 `vTaskDelay()`。
9. NVIC 改为 Group 4；USART 中断库优先级改为 6；FreeRTOS syscall 边界为 5。
10. 健康任务根据控制任务心跳喂 IWDG，并每 5 秒检查各任务栈水位。

## 3. 正确性审查结论

| 项目 | 结果 | 证据或处理 |
|---|---|---|
| 原工程隔离 | 通过 | 所有新增和修改均位于 `BMS_F407_BQ_RTOS/`；最终再次核对源目录聚合哈希 |
| Kernel 版本和 port | 通过 | V11.3.0 + `RVDS/ARM_CM4F`，ARMCC5 实际构建成功 |
| 静态内存 | 通过 | 任务和队列均使用静态 API；未加入 `heap_x.c` |
| SysTick 路由 | 通过 | map 显示 SVC、PendSV、SysTick 均来自 `port.o` |
| 中断分组 | 通过 | 启动时使用 `NVIC_PriorityGroup_4`；编译路径无 Group 2 初始化 |
| BQ 所有权 | 通过 | 运行期 BQ/MOS调用集中在控制任务；通信任务只发控制请求 |
| CC 去重 | 通过 | 清除 `CC_READY` 成功后递增序号并入队；队列满有丢样计数，SOC检测序号跳变 |
| 手动 MOS 安全边界 | 通过 | OFF 始终允许；已有对应保护标志时拒绝 ON；保护检测继续运行 |
| 看门狗 | 通过（代码） | 启动阶段已启用；调度后只有健康任务在控制心跳有效时喂狗 |
| 日志并发 | 通过 | 多任务只向 FreeRTOS Queue 写消息；DMA 只在通信任务中启动，完成中断只通知该任务 |
| 代码格式 | 通过 | 新文件统一四空格缩进、Allman 大括号、固定宽度类型和显式单位后缀 |

## 4. 构建结果

构建命令使用 Keil UV4 的 Build 模式，结果记录在 `build_freertos.log`：

```text
Program Size: Code=44964 RO-data=27284 RW-data=2488 ZI-data=42328
0 Error(s), 0 Warning(s)
```

链接 map 进一步确认：

```text
SVC_Handler      -> port.o
PendSV_Handler   -> port.o
SysTick_Handler  -> port.o
```

## 5. 尚未完成的硬件验证

当前结果代表“代码和ARMCC5构建审查通过”，不等于已完成目标板验证。烧录后必须验证：

1. 调度器持续运行，五个任务心跳和实际周期正确。
2. DWT 软件 I2C 在任务切换和中断负载下满足 BQ76920 时序。
3. 每个 `CC_READY` 只产生一个序号；1 小时参考电流积分无重复或漏样。
4. USART1/USART2 连续命令、队列满和 RX 溢出计数行为。
5. AUTO/MANUAL切换、保护中拒绝开MOS、故障恢复和重复SCD/OCD行为。
6. 控制任务卡死时 IWDG 在约4秒后复位。
7. 最坏故障、双串口遥测和AI推理同时运行时的栈水位与任务deadline。
8. 如果硬件接出了BQ76920 ALERT，再增加EXTI事件驱动；当前首版使用50 ms `SYS_STAT` 后备轮询。
