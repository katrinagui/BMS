# BMS_F407_BQ FreeRTOS 移植项目文档

> 文档状态：FreeRTOS 官方约束复核版（Draft v0.2）  
> 基线工程：`../BMS_F407_BQ`  
> 目标工程：`BMS_F407_BQ_RTOS`  
> 目标平台：STM32F407VET6 + BQ76920 + Keil MDK-ARM  
> 编写日期：2026-08-08

## 1. 文档目的

本文档用于记录当前裸机 BMS 固件的实际结构，并给出后续在本目录中移植 FreeRTOS 的设计基线、任务划分、资源归属、风险和验收方法。

本阶段只建立项目认知和迁移方案，不修改 `BMS_F407_BQ` 的现有业务代码，也不提前决定尚未验证的实现细节。后续移植遵循以下原则：

1. `BMS_F407_BQ` 保持为可对照的裸机基线，RTOS 改动仅发生在本目录。
2. 第一目标是行为等价，不在移植过程中同时重写保护算法、SOC 算法或通信协议。
3. 安全保护优先于通信、日志和 AI 推理。
4. 中断只采集事件，不执行耗时 I2C、格式化输出或复杂业务。
5. 每个外设和共享状态必须有明确的所有者，避免多个任务无序访问。

## 2. 当前项目概览

当前固件是一套面向 5 串锂电池组的电池管理系统：

- MCU：STM32F407VET6，Cortex-M4F，工程按 168 MHz 运行。
- AFE：TI BQ76920，7 位地址 `0x08`，软件 I2C，带 CRC-8。
- 电芯采集：5 路电芯电压。
- 温度采集：BQ76920 TS1 外接热敏电阻。
- 电流采集：BQ76920 库仑计，代码按等效 5 mΩ 采样电阻计算。
- 保护：硬件 OV/UV/SCD/OCD 与软件 OV/UV/OT/UT 双层保护。
- 执行器：充电 MOS、放电 MOS、5 路被动均衡。
- 通信：USART1 调试口和 USART2 蓝牙串口。
- SOC：OCV 初始化 + 100 ms 安时积分；另有 X-CUBE-AI/Edge AI 模型估算。
- 可靠性：IWDG，当前配置约 4 s 超时。

需要特别区分“现有裸机定时方式”和“BQ76920 实际数据节拍”：BQ76920 的电芯/包数据完整更新周期为 250 ms，温度更新周期为 2 s，连续库仑计每 250 ms 给出该区间的平均电流。现有 10 ms 轮询和 100 ms 积分是 MCU 调用周期，不代表 AFE 每 10/100 ms 都产生了新数据。RTOS 版本必须按新样本序号/CC_READY/ALERT 处理，不能重复把同一 CC 样本当成多个新样本。

从现有链接映射 `../BMS_F407_BQ/map.txt` 可见：

| 指标 | 当前值 | STM32F407VET6 资源 | 备注 |
|---|---:|---:|---|
| ROM | 63,872 B | 512 KiB Flash | 约 12.2% |
| RO | 63,144 B | — | 代码与只读数据 |
| RW + ZI | 24,488 B | 128 KiB 主 SRAM | 约 18.7% |
| CCM RAM | 当前工程未显式使用 | 64 KiB | DMA 不可访问 CCM，后续需谨慎规划 |

当前资源余量足以加入 FreeRTOS，但任务栈必须实测，不应按“RAM 充足”盲目放大。

## 3. 工程结构

裸机基线主要目录如下：

```text
BMS_F407_BQ/
├─ CORE/                 CMSIS Cortex-M4 与启动文件
├─ FWLIB/                STM32F4 Standard Peripheral Library
├─ SYSTEM/
│  ├─ delay/             基于 SysTick 的阻塞式 us/ms 延时
│  ├─ sys/               位带、GPIO 访问宏和系统配置
│  └─ usart/             旧串口模板（当前 Keil 工程未加入该 usart.c）
├─ HARDWARE/
│  ├─ BQ76920.c/h        AFE 寄存器、采集、FET、均衡驱动
│  ├─ BQ76920_Reg.h      寄存器地址
│  ├─ MyI2C.c/h          PB6/PB7 软件 I2C
│  ├─ MY_hanshu.c/h      保护、恢复、FET 组合逻辑、均衡策略
│  ├─ Serial.c/h         USART1
│  ├─ Bluetooth.c/h      USART2
│  ├─ DMA.c/h            USART1/USART2 TX DMA
│  └─ LED/               PB10~PB15 LED
├─ RGA/                  ST Edge AI 网络、权重与运行库
└─ USER/
   ├─ main.c             初始化、调度、SOC、命令和 AI 集成
   ├─ stm32f4xx_it.c     Cortex-M 异常模板
   └─ project.uvprojx    Keil 工程
```

当前目标目录 `BMS_F407_BQ_RTOS` 在编写本文前为空。后续建议保持与裸机工程相近的底层目录，同时将应用层拆出：

```text
BMS_F407_BQ_RTOS/
├─ App/                  任务、业务服务、系统状态
├─ BSP/                  板级外设初始化
├─ Drivers/              BQ76920、软件 I2C、串口、DMA、LED
├─ Middlewares/FreeRTOS/ FreeRTOS Kernel 与 portable
├─ RGA/                  AI 生成代码和运行库
├─ Core/                 启动、CMSIS、异常与系统时钟
├─ USER/                 main、FreeRTOSConfig、Keil 工程
├─ docs/                 设计、验证与变更记录
└─ README.md             本文档
```

目录结构在实际复制基线工程后再落地，避免仅为形式做大规模改名。

## 4. 硬件与外设映射

| 功能 | 外设/引脚 | 当前配置 | RTOS 关注点 |
|---|---|---|---|
| BQ76920 SCL | PB6 | 软件开漏 I2C | 微秒时序；总线互斥；不可在 ISR 调用 |
| BQ76920 SDA | PB7 | 软件开漏 I2C | 具备 9 个时钟的总线恢复逻辑 |
| 调试串口 | USART1 PA9/PA10 | 115200, 8N1；RX 中断；DMA2 Stream7 Ch4 TX | RX 改环形缓冲/队列；TX 串行化 |
| 蓝牙串口 | USART2 PA2/PA3 | 115200, 8N1；RX 中断；DMA1 Stream6 Ch4 TX | 实际产品配置为 115200；TX 由 DMA 完成中断驱动 |
| 指示灯 | PB10~PB15 | 6 路，低电平有效 | LED1~5 显示均衡，LED6 显示人工干预 |
| 安时积分节拍 | TIM6 | 100 ms 更新中断 | 可保留硬件节拍或改软件定时器/周期任务 |
| 看门狗 | IWDG | 约 4 s | 不能由单一普通任务无条件喂狗 |
| FPU | Cortex-M4 CP10/CP11 | 已开启 | FreeRTOS CM4F 端口需启用硬浮点上下文支持 |

注意：USART1、USART2 和 TIM6 当前抢占优先级分别为 1、1、2（优先级分组 2）。引入 FreeRTOS 后，所有调用 `...FromISR()` API 的中断优先级必须满足 `configMAX_SYSCALL_INTERRUPT_PRIORITY` 约束，不能直接沿用现值而不校验。

## 5. 裸机软件行为基线

### 5.1 上电初始化

当前 `main()` 的顺序是：

1. 设置 NVIC 优先级分组。
2. 初始化 SysTick 阻塞延时并使能 FPU。
3. 配置并启动 IWDG。
4. 初始化 USART1、USART2、软件 I2C、LED、TIM6。
5. 循环初始化 BQ76920，失败时每 500 ms 重试。
6. 初始化 AI 网络。
7. 清除 BQ76920 上电锁存故障。
8. 开启充电和放电 MOS。
9. 进入约 10 ms 的永久主循环。

RTOS 版本中，调度器启动前只能做不会长期阻塞的基础初始化。BQ76920 无限重试、故障降级和启动就绪通知应由初始化任务管理。

### 5.2 主循环数据流

```text
BQ76920 SYS_STAT ──> 硬件故障处理 ──> 软件故障标志 ──┐
                                                       ├─> FET 决策 ─> CHG/DSG MOS
电芯/温度缓存 ──> OV/UV/OT/UT 检测与恢复 ────────────┘
      │
      ├─> 均衡选择 ─> CELLBAL1 + LED1~5
      ├─> 状态打印 ─> USART1 / USART2
      └─> AI 输入（每秒）

BQ76920 CC ──> 电流 ──> 充放电判断
      ├─> 100 ms 安时积分 ─> SOC
      └─> AI 输入
```

主循环宣称周期为 10 ms，但实际周期是“本轮所有工作耗时 + 10 ms”。软件 I2C、寄存器重试、双串口格式化输出和阻塞 DMA 都会产生抖动，因此不能把现有循环次数直接视为精确定时源。

### 5.3 保护阈值

软件保护的当前代码值如下：

| 保护 | 触发值 | 恢复值 | 动作 |
|---|---:|---:|---|
| 单体过压 OV | > 4195 mV | 全部 ≤ 4100 mV | 关闭 CHG |
| 单体欠压 UV | < 2515 mV | 全部 ≥ 3000 mV | 关闭 DSG |
| 过温 OT | > 60 ℃ | ≤ 55 ℃ | 关闭 CHG、DSG |
| 欠温 UT | < -10 ℃ | ≥ -5 ℃ | 关闭 CHG、DSG |
| 充电识别 | 电流 > 0.01 A | 电流 ≤ 0 A | 更新 CHG 状态 |

BQ76920 初始化还写入：

- `PROTECT1 = 0x8C`：SCD 配置。
- `PROTECT2 = 0x0B`：OCD 配置。
- `PROTECT3 = 0x50`：UV/OV 延时配置。
- `OV_TRIP = 0xAF`。
- `UV_TRIP = 0x96`。
- `CC_CFG = 0x19`。
- `SYS_CTRL1 = 0x18`：ADC + 外部 TS1。
- `SYS_CTRL2 = 0x40`：连续库仑计，随后通过 `0x43` 开启 CHG/DSG。

寄存器对应的精确物理阈值会受芯片工厂 ADC gain/offset 影响，移植测试时应读回寄存器并结合实测确认，不能只依赖源码注释。

### 5.4 故障处理

- `DEVICE_XREADY`、`OVRD_ALERT`：关闭/重配 AFE、清状态、重新初始化并恢复 FET。
- SCD/OCD：第一次触发尝试自动恢复；重复触发进入人工干预。
- `Manual_Intervention()`：关闭 FET、点亮 LED6、打印原因，然后永久循环等待复位。
- 硬件 OV/UV 与软件 OV/UV 共用故障标志参与 FET 状态决策。

FreeRTOS 中不应让普通业务任务永久死循环占用 CPU。建议将人工干预表示为系统 `FATAL` 状态：可靠关闭 FET、停止均衡、记录原因，只保留诊断通信，并停止健康看门狗投票以触发复位或等待人工复位。具体策略需结合产品安全要求确认。

### 5.5 均衡

当前策略每轮选择最高电压电芯；当最高值比次高值高 20 mV 时开启该路均衡，并尝试保持目标至少约 1 s。故障时关闭全部均衡。

当前“1 s”依据 10 ms 主循环计数得到，RTOS 后必须改用 tick/绝对时间，避免任务执行时间改变均衡保持时间。

### 5.6 SOC

安时积分路径：

- TIM6 每 100 ms 置 `g_integrate_flag`。
- 主循环看到标志后读取 CC 电流并积分。
- 首次成功执行时，按 5 节平均电压查 OCV 表得到初始 SOC。
- `SOC = OCV 初值 + 净 Ah / 2.0 Ah × 100%`，结果限制在 0~100%。
- 当前电流修正系数 `CC_TRIM = 0.9900`。

重要限制不止是 `g_integrate_flag` 为单 bit：

- 如果主循环阻塞超过多个 100 ms 周期，中断事件会合并，造成 MCU 侧积分触发丢失。
- BQ76920 连续库仑计提供的是约 250 ms 区间平均值，并通过 `CC_READY` 表示新结果；当前代码每 100 ms 读取一次，却没有为每份 CC 结果维护唯一序号，因此可能把同一个 AFE 样本重复积分，也可能在阻塞时错过新样本。

RTOS 后应以 `CC_READY`/ALERT（或可靠后备轮询）获取每个新结果，为其生成单调递增的 `cc_sequence`，`SocTask` 仅对未处理过的序号积分一次，并使用该样本覆盖区间或实测时间差，不能简单照搬 100 ms 定时器。

AI 路径：

- 每 1 s 输入平均单体电压、电流、温度。
- 50 个样本形成滑动窗口，预热约 50 s。
- 输入归一化并钳位到 `[0, 1]`。
- 使用 ST Edge AI Core v4.0 同步推理。
- 当前输出附加 `+0.23` 偏差修正后钳位。

AI SOC 属于非安全关键、计算密集型功能，应使用低优先级独立任务；不得阻塞保护和采集路径。

### 5.7 通信协议

USART1 和 USART2 共用同一命令处理函数，以 CR/LF 结束：

| 命令 | 当前行为 |
|---|---|
| `1` | 输出完整状态 |
| `2` / `3` | 开 / 关 DSG MOS |
| `4` / `5` | 开 / 关 CHG MOS |
| `6` | 清软件故障标志及 SCD/OCD 恢复记录 |
| `7` | 查询 AI SOC |

当前 RX 中断只保存“最后一个字节 + 到达标志”，连续字节到达而主循环未及时读取时可能覆盖。RTOS 版本应使用每路独立环形缓冲或 StreamBuffer；命令解析仍可复用现有协议。

当前 DMA TX 会轮询等待 DMA 和 USART TC，属于同步阻塞发送。RTOS 版本应由单一通信 TX 服务持有 DMA，通过队列排队，并由 DMA 完成中断通知任务；至少必须用互斥锁防止并发覆盖内部 256 B 缓冲区。

## 6. FreeRTOS 目标架构

### 6.1 设计原则

- BQ76920 总线只有一个逻辑所有者。
- 保护决策使用同一份时间一致的采集快照。
- 所有安全动作都能在确定的最长延迟内执行。
- 日志拥塞不得反压保护任务。
- ISR 与任务间只传递最少事件/字节。
- 任务周期使用 `vTaskDelayUntil()` 或硬件时间戳，不用循环次数。
- 先使用静态任务/队列分配，便于内存预算和失效分析。

### 6.2 建议任务划分

第一版控制在 5 个业务任务。任务优先级数值在 `FreeRTOSConfig.h` 确定后统一定义，表中只描述逻辑顺序：

| 任务 | 逻辑优先级 | 周期/触发 | 主要职责 | 禁止事项 |
|---|---:|---|---|---|
| `BmsControlTask` | 最高业务优先级 | ALERT（若已连接）+ 后备轮询；250 ms 新测量节拍 | BQ76920 唯一所有者；处理 SYS_STAT、完整采集、保护、恢复、FET、均衡；发布带序号快照 | 不做 printf、AI 推理；不每 10 ms 重读全部电芯 |
| `SocTask` | 中高 | 新 CC 样本通知（约 250 ms） | 消费控制任务发布的新 CC 样本，按实际 `dt` 做安时积分和 OCV 管理 | 不直接访问 BQ 总线；不重复积分同一序号 |
| `CommTask` | 中 | RX StreamBuffer、TX 队列、1 s 遥测事件 | 两路组帧/命令解析、控制请求、异步 DMA TX、状态格式化 | 不直接控制 FET；不阻塞等待慢速串口线空闲 |
| `HealthTask` | 中低 | 固定监督窗口 | 检查关键任务心跳、deadline miss、栈水位和错误计数；条件满足才喂 IWDG | 不放入 Idle Hook；不无条件喂狗 |
| `AiTask` | 最低 | 每 1 s 的有效快照 | 维护 50 点窗口并推理 | 不参与安全保护；不持有通信或 BQ 资源 |

`BmsControlTask` 内采用多速率调度，而非创建多个访问 BQ 的任务：

- 硬件 SCD/OCD/OV/UV 由 AFE 自主执行关断，主控负责读取、诊断和恢复。
- 若 ALERT 已接 MCU，优先由 EXTI 唤醒控制任务；否则保留短周期 SYS_STAT 后备轮询，周期需实测确定。
- 电芯和包数据最多按 250 ms 新数据节拍读取。
- TS1 温度按 2 s 更新节拍读取，保护可持续使用最近一次仍在有效期内的温度。
- FET 和均衡只在目标变化、故障事件或定期校验时读写，避免重复占用软件 I2C。

选择 5 个任务是为了明确所有权，而不是追求任务数量。后续只有在运行时间测量证明单个 `CommTask` 无法同时服务两路 DMA 时，才拆分 UART TX 任务。

### 6.3 状态与消息模型

建议建立一份版本化的 `BmsSnapshot`，由控制任务发布，其他任务只读副本：

```c
typedef struct {
    uint32_t timestamp_ms;
    uint32_t sequence;
    uint32_t cc_sequence;
    uint16_t cell_mv[5];
    float temperature_c;
    float current_a;
    float soc_ah_pct;
    float soc_ai_pct;
    uint16_t fault_bits;
    uint8_t chg_on;
    uint8_t dsg_on;
    uint8_t balance_cell;
    uint16_t valid_bits;
} BmsSnapshot;
```

这是设计草案，不是要求立即新增的 API。实现可选队列覆盖（长度 1）或短临界区双缓冲。禁止多个任务直接读写当前散落的全局变量。

控制请求建议定义为消息：

- `REQ_CHG_ON/OFF`
- `REQ_DSG_ON/OFF`
- `REQ_CLEAR_FAULTS`
- `REQ_PRINT_STATUS`

所有改变 FET 或故障状态的请求最终由 `BmsControlTask` 执行，从而保持寄存器访问和状态机顺序一致。

### 6.4 同步对象

| 对象 | 类型 | 用途 |
|---|---|---|
| `afe_event` | 任务通知位或 indexed notification | ALERT/周期/控制事件唤醒控制任务；不同事件不能互相覆盖 |
| `control_request_queue` | Queue | 通信任务向控制任务提交控制请求 |
| `snapshot_queue` | 长度 1 Queue 或双缓冲 | 发布最新 BMS 状态 |
| `uart1_rx` / `uart2_rx` | StreamBuffer | ISR 写入、通信任务读取 |
| `uart1_tx` / `uart2_tx` | Queue | 待发送消息，满时低等级日志可丢弃 |
| `tx_done` | 任务通知 | DMA 完成 ISR 唤醒发送者 |

若始终坚持 BQ76920 只有控制任务访问，则不需要 I2C mutex；这是优于“所有调用点都加锁”的简单方案。SOC 所需数据由快照提供。

StreamBuffer 的官方实现假定只有一个写者和一个读者。因此每路 UART RX 必须严格保持“该 UART ISR 单写、`CommTask` 单读”；不能让其他任务同时向同一 RX StreamBuffer 写入。任务通知也不是通用消息队列：同一任务承载 ALERT、两个 DMA 完成等多类事件时，应使用通知位或通知数组的独立索引，并在设计中固定每个索引的用途。

## 7. 时间基准与中断设计

### 7.1 SysTick 冲突

当前 `delay.c` 在非 OS 模式中反复重装和启停 SysTick。FreeRTOS 默认也使用 SysTick 产生内核 tick，两者不能并存。

迁移方案：

- SysTick 归 FreeRTOS 独占。
- 任务级毫秒延时改为 `vTaskDelay()` / `vTaskDelayUntil()`。
- 软件 I2C 所需微秒延时改用 DWT CYCCNT 或一个独立通用定时器忙等。
- 调度器启动前的短延时使用独立 bare-metal delay；启动后不得重配 SysTick。
- `SVC_Handler`、`PendSV_Handler`、`SysTick_Handler` 只能有一套 FreeRTOS 路由。推荐在 `FreeRTOSConfig.h` 将 `vPortSVCHandler`、`xPortPendSVHandler`、`xPortSysTickHandler` 映射到启动文件使用的 CMSIS 名称，并删除 `stm32f4xx_it.c` 中对应的空实现；也可以直接修改向量表，但两种方法只能选一种。

采用宏映射时可使用：

```c
#define vPortSVCHandler    SVC_Handler
#define xPortPendSVHandler PendSV_Handler
#define xPortSysTickHandler SysTick_Handler
```

这些宏必须在编译 `port.c` 时可见。链接 map 中应只出现一套实际处理函数，并在硬件上验证 tick 递增和高、低优先级任务切换。

### 7.2 中断优先级

STM32F407 的设备头文件明确 `__NVIC_PRIO_BITS = 4`。现有裸机使用 `NVIC_PriorityGroup_2`，会把优先级位拆成抢占优先级和子优先级，不适合作为 FreeRTOS 基线。迁移时必须在启动调度器前改为 `NVIC_PriorityGroup_4`，让 4 位全部用于抢占优先级，并且运行期间不得再次修改分组。

推荐使用易读的“库优先级”定义，再转换为硬件左移后的值：

```c
#define configPRIO_BITS                              4
#define configLIBRARY_LOWEST_INTERRUPT_PRIORITY     15
#define configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY 5
#define configKERNEL_INTERRUPT_PRIORITY \
    (configLIBRARY_LOWEST_INTERRUPT_PRIORITY << (8 - configPRIO_BITS))
#define configMAX_SYSCALL_INTERRUPT_PRIORITY \
    (configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY << (8 - configPRIO_BITS))
```

数值 `5` 是建议起点而非芯片固定值。使用该示例时：

- CMSIS/SPL 数值优先级 `0~4` 高于 FreeRTOS syscall 边界，不能调用任何 FreeRTOS API。
- 数值优先级 `5~15` 可以调用以 `FromISR` 结尾的 API。
- SysTick 和 PendSV 由端口设置为最低逻辑优先级。
- 当前 USART1/USART2 的数值优先级 1、TIM6 的 2，如果改为调用 `...FromISR()`，必须调整到 `5~15` 范围，不能原样沿用。

此外必须明确：

- 高于 `configMAX_SYSCALL_INTERRUPT_PRIORITY` 的中断不得调用任何 FreeRTOS API。
- USART RX、DMA TX 完成若使用 `FromISR` API，必须配置为内核允许的逻辑优先级。
- ISR 末尾根据 `xHigherPriorityTaskWoken` 执行 `portYIELD_FROM_ISR()`。
- 统一在一个文件记录所有 IRQ 优先级，禁止驱动各自随意硬编码。
- 打开 `configASSERT()`；Cortex-M4F 端口会用它检查非法 ISR 优先级和错误的 PRIGROUP 设置。

### 7.3 多速率周期与 deadline

- 不再把“10 ms”作为全量 BQ76920 采集周期。软件 I2C 的完整 5 节读取本身可能超过 10 ms，AFE 也只每 250 ms产生一组新电芯数据。
- `BmsControlTask` 由 ALERT/后备轮询唤醒，在 250 ms 新数据边界完成一次一致快照；温度按 2 s 更新。
- `SocTask` 对每个唯一 `cc_sequence` 只积分一次，`dt` 优先取相邻 CC 样本时间戳，正常约为 0.25 s。
- 如果继续使用 `xTaskDelayUntil()` 做后备轮询，必须检查任务是否错过 deadline。任务执行时间超过周期时，DelayUntil 不会自动补偿已丢失的业务样本。
- 均衡保持时间采用 tick/time difference，不再使用函数调用次数。
- AI 和遥测采用 1 s 事件或绝对周期，不依赖 8 位循环计数器。
- FreeRTOS 软件定时器只适合短小、不阻塞的回调；BQ I2C、日志输出、AI 和保护恢复不得放入 timer callback。首版没有必要启用软件定时器。

## 8. 并发与安全风险清单

| 风险 | 当前表现 | RTOS 下可能后果 | 处理要求 |
|---|---|---|---|
| SysTick 双重占用 | delay 重装 SysTick | 调度异常、时间失真 | SysTick 仅归内核 |
| BQ 总线并发 | 多函数直接访问软件 I2C | 时序破坏、寄存器读写交叉 | 单任务所有权 |
| DMA TX 共享缓冲 | 256 B 静态缓冲 + 阻塞轮询 | 消息覆盖、优先级反转 | 队列化、完成中断 |
| RX 单字节槽 | 新字节覆盖旧字节 | 命令丢失 | StreamBuffer/环形缓冲 |
| 单 bit 积分标志 | 周期合并，且与 AFE 250 ms CC 节拍不一致 | SOC 漂移/重复旧样本 | CC 样本序号 + 实际 dt |
| 全局变量无保护 | 多上下文读写 | 撕裂快照、状态不一致 | 快照/单写者 |
| `strtok()` | 内部静态状态 | 多任务调用不安全 | 单解析任务或 `strtok_r` |
| `printf` 浮点格式化 | 栈和 CPU 开销较大 | 保护任务超时 | 仅低优先级遥测任务 |
| 无限阻塞故障处理 | `while(1)` | 某任务死亡但系统仍喂狗 | 显式 FATAL 状态和健康投票 |
| 看门狗单点喂狗 | 主循环无条件喂 | 局部任务死锁不被发现 | 多任务健康位图 |
| 初始化无限重试 | BQ init 永久循环 | 调度器无法启动/无诊断 | 初始化任务 + 有界退避 |
| FPU 任务上下文 | AI/float 大量使用 | 上下文或栈配置错误 | CM4F port + 栈实测 |
| PRIGROUP 不兼容 | 当前 `NVIC_PriorityGroup_2` 含子优先级 | FromISR 断言或内核临界区失效 | 改为 `NVIC_PriorityGroup_4` |
| StreamBuffer 多写者 | 误把 StreamBuffer 当通用队列 | 缓冲区状态损坏 | 每实例严格单写者、单读者 |
| 软件 Timer 回调阻塞 | 在 timer daemon 中执行 I2C/日志 | 所有软件定时器延迟或死锁 | 首版关闭 timers；回调只发事件 |

## 9. FreeRTOS 初始配置建议

### 9.1 内核版本、编译器与移植层

当前 Keil 工程明确使用 **ARMCC 5.06 update 5 (build 528)**，并且 `uAC6=0`。因此不能笼统选择任意 `ARM_CM4F` 目录：

- 已固定使用 FreeRTOS Kernel **V11.3.0** 正式发布 tag，来源为 FreeRTOS 官方 GitHub 仓库；内核完整保存在 `FreeRTOS-Kernel/`，没有携带嵌套 `.git`。
- ARMCC5 对应 portable 目录为 `portable/RVDS/ARM_CM4F`，所需文件为该目录的 `port.c` 和 `portmacro.h`。
- Keil 工程必须开启硬件单精度 FPU。官方 ARM_CM4F port 在未启用硬件浮点编译选项时会直接报错，并在启动调度器时启用 VFP/lazy stacking；现有手工写 `SCB->CPACR` 可在验证后删除为冗余初始化。
- 若以后升级到 Arm Compiler 6，必须改用与 AC6 匹配的 portable 层并单独回归，不能只切换 Keil 编译器选项。

首版最小内核源文件建议：

```text
tasks.c
queue.c
list.c
stream_buffer.c       # 使用 UART RX StreamBuffer 时需要
portable/RVDS/ARM_CM4F/port.c
```

只有真正使用对应功能时才加入 `timers.c`、`event_groups.c`。纯静态分配时不需要加入 `heap_*.c`；若后续允许动态分配，必须明确选择且只能加入一个 heap 实现。

### 9.2 建议起始配置

以下是第一版起点，必须通过编译、运行时水位和时序测量调整：

| 配置项 | 建议起值 | 理由 |
|---|---:|---|
| `configCPU_CLOCK_HZ` | 168 MHz | 与当前系统时钟一致 |
| `configTICK_RATE_HZ` | 1000 Hz | 直接表达 1/10/100/1000 ms 周期 |
| `configUSE_PREEMPTION` | 1 | 保护任务可抢占遥测/AI |
| `configUSE_TIME_SLICING` | 1 | 同优先级任务公平运行 |
| `configUSE_16_BIT_TICKS` | 0 | 使用 32 位 tick，避免短回绕周期 |
| `configMAX_PRIORITIES` | 6（起点） | 足够表达控制、SOC、通信、健康、AI 和 Idle；避免无意义地过多 |
| `configSUPPORT_STATIC_ALLOCATION` | 1 | 可审计内存占用 |
| `configSUPPORT_DYNAMIC_ALLOCATION` | 0（首选） | 避免运行期堆不确定性 |
| `configCHECK_FOR_STACK_OVERFLOW` | 2 | 开启栈溢出检查 |
| `configUSE_MALLOC_FAILED_HOOK` | 0（纯静态时） | 只有启用 `pvPortMalloc`/heap 时才有意义 |
| `configUSE_MUTEXES` | 0（首版） | 通过 BQ/串口单一所有者避免共享；只有出现已确认的互斥资源时才启用 |
| `configUSE_TASK_NOTIFICATIONS` | 1 | 高效 ISR/任务事件 |
| `configTASK_NOTIFICATION_ARRAY_ENTRIES` | ≥3（若版本支持） | 区分不同 DMA/控制事件，避免通知值复用冲突 |
| `configUSE_TIMERS` | 0（首版） | 当前周期任务不需要 timer daemon；减少一个隐式任务和栈 |
| `configUSE_IDLE_HOOK` / `configUSE_TICK_HOOK` | 0 | 首版不在 hook 中放业务逻辑 |
| `configUSE_NEWLIB_REENTRANT` | 0 | 当前 ARMCC C 库不使用 newlib；格式化由单一 CommTask 串行化 |
| `configUSE_TRACE_FACILITY` | 1（调试期） | 任务状态与运行统计 |

纯静态配置还必须满足以下配套条件：

- 所有任务使用 `xTaskCreateStatic()`，队列使用 `xQueueCreateStatic()`，StreamBuffer 使用静态创建 API。
- 为 Idle Task 提供静态 TCB/stack。可使用所选内核版本支持的 `configKERNEL_PROVIDED_STATIC_MEMORY=1`，或实现 `vApplicationGetIdleTaskMemory()`；二选一并记录。
- 如果以后启用软件定时器且保持静态分配，还必须为 Timer Task 提供静态内存（内核提供或 `vApplicationGetTimerTaskMemory()`）。
- 提供 `vApplicationStackOverflowHook()` 和有诊断能力的 `configASSERT()`；二者不应只悄悄死循环，应至少保存任务/文件/行号后进入安全状态或等待看门狗。

不要现在固定任务栈大小。FreeRTOS 的 stack depth 单位是 `StackType_t` 个数，在 Cortex-M4F 上通常为 4 字节，不是字节数。先按调用链给保守初值，再通过 `uxTaskGetStackHighWaterMark()` 在最坏工况下测量，重点关注 AI、浮点格式化和故障路径。水位检查只能反映已经执行过的路径，不能替代边界分析。

## 10. 分阶段移植计划

### 阶段 0：冻结与测量裸机基线

工作：

- 记录当前 Keil 编译器版本、优化等级、ROM/RAM。
- 在硬件上记录 10 ms 循环实际周期与最大抖动。
- 保存正常、充电、放电、OV/UV/OT/UT、SCD/OCD 的串口日志。
- 校验两路串口协议和上位机兼容性。

验收：裸机基线可编译、可烧录、关键测试日志可重复。

### 阶段 1：复制工程并引入最小 FreeRTOS

工作：

- 将必要源码复制到本目录，保持原目录不变。
- 固定正式 FreeRTOS Kernel 版本，加入 ARMCC5 对应的 `portable/RVDS/ARM_CM4F` 和 `FreeRTOSConfig.h`。
- 将 NVIC 改为 `NVIC_PriorityGroup_4`，定义并核查全部 IRQ 优先级。
- 解决 SVC/PendSV/SysTick handler 冲突，确认向量表实际指向 FreeRTOS handlers。
- 完成纯静态 Idle Task 内存和 stack overflow/configASSERT hooks。
- 建立一个启动任务和 LED 心跳验证任务。

验收：调度器稳定运行，IWDG 策略明确，无 BQ 业务迁移。

### 阶段 2：迁移时间与底层驱动

工作：

- 将微秒延时从 SysTick 迁出。
- 验证软件 I2C 波形、频率、CRC 与总线恢复。
- 将 UART RX 改为环形缓冲/StreamBuffer。
- 将 DMA TX 改为队列 + 完成中断，或先加互斥完成兼容版本。

验收：BQ 寄存器连续读写无误；双串口压力测试无丢命令、无死锁。

### 阶段 3：迁移 BMS 控制任务

工作：

- 保持保护决策顺序，整体搬入单一 `BmsControlTask`，但按 BQ76920 250 ms/2 s 数据节拍拆分内部多速率动作。
- 以快照发布采集数据。
- 将均衡计时从循环计数改为 tick。
- 将命令的 FET 操作改为控制请求。

验收：各保护触发/恢复值和 MOS 行为与确认后的基线一致；每个 AFE 新样本只处理一次；记录控制任务最坏执行时间、后备轮询延迟和 deadline miss。

### 阶段 4：迁移 SOC、遥测和 AI

工作：

- SOC 消费唯一 CC 样本（正常约 250 ms）并使用实际 `dt`。
- 遥测与保护任务解耦。
- 最后接入 AI 任务，测量推理时间和栈水位。

验收：长时间安时积分无丢周期；通信拥塞和 AI 推理不影响保护延迟。

### 阶段 5：可靠性与回归

工作：

- 建立任务健康投票看门狗。
- 实现栈溢出、malloc 失败、HardFault 诊断。
- 执行故障注入、通信洪泛、I2C NACK/总线卡死和长稳测试。

验收：任何单一非安全任务卡死不会延误关断；关键任务异常能触发安全状态或看门狗复位。

## 11. 验证矩阵

| 类别 | 测试项 | 通过标准 |
|---|---|---|
| 启动 | BQ 正常/缺失/CRC 错误 | 正常进入 Ready；异常可诊断且 FET 保持安全 |
| 调度 | 控制任务响应与多速率周期 | ALERT/后备轮询响应满足预算；250 ms/2 s 动作无持续 deadline miss |
| 电压 | 5 节采集与缓存一致性 | 同一快照时间一致，无半新半旧数据 |
| 温度 | 正常、开路、极端值 | 数据有效性被标记，保护策略明确 |
| OV/UV | 触发与恢复 | 阈值、迟滞和对应 MOS 与基线一致 |
| OT/UT | 触发与恢复 | 双 MOS 动作与基线一致 |
| SCD/OCD | 首次与重复触发 | 首次恢复、重复进入人工干预策略 |
| 均衡 | 20 mV 边界、目标切换 | 故障立即关闭；保持时间基于真实时间 |
| SOC | 1 h 充放电积分 | 每个新 CC 样本只积分一次，无重复/漏样；与参考电流积分误差在需求范围 |
| UART RX | 连续命令/长命令/双通道 | 无覆盖、越界或跨通道串扰 |
| UART TX | 双通道并发日志 | DMA 缓冲无覆盖，保护任务不被阻塞 |
| AI | 50 s 预热与连续推理 | 推理失败可降级；不影响保护周期 |
| IWDG | 分别卡死控制、通信、AI | 控制任务卡死时停止喂狗并复位；非关键任务策略符合健康矩阵 |
| IRQ | 非法/合法 FromISR 优先级 | 非法配置触发 configASSERT；合法配置稳定运行 |
| RTOS 内存 | 静态对象、Idle Task 内存 | 调度器启动成功，无未预期 heap 依赖 |
| 内存 | 最坏路径栈水位 | 每个任务保留经评审的安全余量，无溢出 |
| 长稳 | 24 h 充放电/通信 | 无死锁、内存增长、任务失联 |

## 12. 已知问题与待确认项

以下内容在开始编码前需要通过硬件、数据手册或产品需求确认：

1. 当前工作区的裸机源码含未提交修改，正式迁移基线应确定具体 commit 或保存补丁。
2. 根 README 与当前源码部分参数不同，例如当前代码 `CC_TRIM` 为 `0.9900`；本文以当前工作区源码为准。
3. 工程链接了大量未使用的标准外设库源文件，移植时是否裁剪应独立处理，不能与行为迁移混在同一提交。
4. `Manual_Intervention` 后应等待人工复位、自动 IWDG 复位，还是保留诊断通信，需要产品安全策略确认。
5. 命令 `2~6` 是用户确认保留的人工调试能力；RTOS 版本需决定 AUTO/MANUAL 的默认模式和命令状态保持语义。
6. 当前故障计数只是 RAM 变量，并非真正“跨复位持久化”；若需要持久化必须设计 Flash/EEPROM 磨损策略。
7. BQ76920 ALERT 引脚是否连接到 MCU、具体引脚为何，当前源码未体现；若硬件具备，建议用 EXTI 降低故障检测延迟。
8. 热敏电阻开路/短路、采集失败时当前代码保留旧温度；RTOS 版本需要明确数据超时和 fail-safe 策略。
9. AI 输出 `+23%` 已由用户实测验证，作为当前模型标定参数保留；更换模型、电芯或归一化链路时再回归，且仍不作为保护依据。
10. 当前均衡注释与实现存在历史表述差异；以“最高相对次高 >20 mV、单路、约 1 s 保持”的现代码为基线。
11. 当前 FET 组合逻辑包含在特定电流方向下清空故障并强制开启全部 MOS 的行为，属于高风险安全逻辑；本次移植保持行为，但量产前必须单独安全评审。
12. FreeRTOS Kernel 已固定为 V11.3.0，并已用 ARMCC 5.06u5 与 `RVDS/ARM_CM4F` port 完成零错误、零警告构建；目标板运行时验证仍需完成。

## 13. 编码与提交约定

- 裸机基线只读；所有 RTOS 代码放在本目录。
- 一次提交只完成一个可验证迁移步骤。
- 驱动接口先兼容，验证后再重构命名和返回值语义。
- 禁止在同一提交中同时改阈值、算法和调度架构。
- 新增任务必须写清周期、优先级、栈、输入、输出和资源所有权。
- 中断处理函数必须标注是否调用 FreeRTOS API 及其优先级约束。
- 每次阶段完成后更新本文档的资源数据、架构决定和验证结果。

## 14. 第一阶段完成定义

当满足以下条件时，可认为 FreeRTOS 最小移植完成：

- RTOS 工程可在 Keil 中从零编译并下载。
- FreeRTOS tick、SVC、PendSV 无冲突，系统持续调度。
- BQ76920 软件 I2C 微秒时序不再依赖 SysTick。
- `BmsControlTask` 由 ALERT/后备轮询可靠唤醒，并按 BQ76920 250 ms/2 s 数据节拍处理唯一新样本。
- USART1/USART2 连续接收不丢字节，DMA 发送不覆盖。
- SOC 不会重复或遗漏 BQ76920 的 250 ms CC 新样本，并按实际 `dt` 积分。
- AI/遥测阻塞不会影响保护任务。
- IWDG 基于关键任务健康状态喂狗。
- 保护、均衡、SOC、通信回归矩阵有实际测试记录。

## 15. FreeRTOS 官方约束审查结论

本轮按 FreeRTOS Kernel 官方文档、官方 Cortex-M4F port 和 BQ76920 数据手册复核后的结论如下：

| 审查项 | 结论 | 本文处理 |
|---|---|---|
| Cortex-M 中断优先级 | 原方案必须修正 | 从 `NVIC_PriorityGroup_2` 改为 Group 4；明确 `0~4` 禁止、`5~15` 允许调用 `FromISR` API（以建议边界 5 为例） |
| SysTick/SVC/PendSV | 风险识别正确，但需唯一绑定方案 | 明确宏映射与直接改向量表二选一，并增加链接与运行验证 |
| ARMCC5 portable 层 | 原文不够具体 | 固定为 `portable/RVDS/ARM_CM4F`；AC6 升级另做迁移 |
| 静态内存 | 方向正确，配套条件不完整 | 补充 Idle/Timer Task 静态内存、纯静态不加入 heap、stack depth 单位和栈溢出 hook |
| ISR 与任务通信 | 方向正确，所有权约束不完整 | ISR 只用 `FromISR`；StreamBuffer 每实例严格单写者/单读者；不同事件用通知位或数组索引 |
| 软件定时器 | 不应承担 BMS 工作 | 首版关闭；将来回调只发事件，禁止在 timer daemon 中做 I2C、日志或 AI |
| 健康监控 | 放在 Idle Hook 不合理 | 使用独立 `HealthTask`；Idle Hook 不阻塞、不承担看门狗健康判定 |
| BQ/SOC 周期 | 原 10/100 ms 方案与 AFE 数据节拍不匹配 | 按 250 ms 电芯/CC、2 s 温度更新处理；以 `cc_sequence` 保证每个新 CC 样本只积分一次 |
| 资源互斥 | 先以所有权消除共享 | 首版关闭 mutex；BQ 只归控制任务、串口只归通信任务，确认存在共享资源后再开启 |

FreeRTOS V11.3.0 与 ARMCC5 的编译兼容性已经验证。仍不能只靠文档判定的项目是：BQ76920 ALERT 的实际硬件连接、各任务最坏执行时间、DWT 软件 I2C 时序和目标板栈余量。这些项目属于硬件验证门槛，未验证前不标记产品级移植完成。

官方依据：

- [FreeRTOS Cortex-M3/M4 移植与中断优先级](https://www.freertos.org/Documentation/02-Kernel/03-Supported-devices/04-Demos/ARM-Cortex/RTOS-Cortex-M3-M4)
- [FreeRTOS Cortex-M 中断与 SysTick 故障排查](https://freertos.org/Why-FreeRTOS/FAQs/Troubleshooting)
- [FreeRTOS Kernel 配置与定制](https://shop.freertos.org/Documentation/02-Kernel/03-Supported-devices/02-Customization)
- [StreamBuffer 的 ISR 接口及单写者/单读者约束](https://freertos.org/xStreamBufferReceiveFromISR.html)
- [FreeRTOS Hook Functions](https://www.freertos.org/Documentation/02-Kernel/02-Kernel-features/12-Hook-functions)
- [FreeRTOS 任务通知作为计数信号](https://freertos.org/Documentation/02-Kernel/02-Kernel-features/03-Direct-to-task-notifications/03-As-counting-semaphore)
- [FreeRTOS Kernel ARMCC/RVDS Cortex-M4F port](https://github.com/FreeRTOS/FreeRTOS-Kernel/tree/main/portable/RVDS/ARM_CM4F)
- [TI BQ76920 数据手册](https://www.ti.com/lit/ds/symlink/bq76920.pdf)

---

本文件是迁移设计基线。实际实现中的每个架构变化都应以测量或硬件约束为依据，并同步更新本文档。
