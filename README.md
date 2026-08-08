# STM32F407 + BQ76920 FreeRTOS BMS

本目录是基于 STM32F407VET6 与 TI BQ76920 的 5 串锂电池 BMS FreeRTOS 工程。它从裸机 `BMS_F407_BQ` 复制而来，原始工程作为对照保留；RTOS 相关改动只在本目录中维护。

项目仓库：[katrinagui/BMS](https://github.com/katrinagui/BMS)

## 主要功能

- 5 节电芯电压采集、TS1 温度采集和 BQ76920 库仑计电流采集。
- BQ76920 硬件 OV/UV/SCD/OCD 保护，以及 MCU 软件 OV/UV/OT/UT 保护。
- CHG/DSG MOS 控制、5 路被动均衡、LED 状态指示。
- OCV 初始 SOC、基于 `CC_READY` 的库仑积分 SOC，以及低优先级 Edge AI SOC 推理。
- USART1 调试串口和 USART2 蓝牙串口，均为 **115200, 8N1**；RX 使用中断环形缓冲，TX 使用 DMA。
- IWDG 看门狗与任务栈水位检查。

## FreeRTOS 架构

工程使用 FreeRTOS Kernel V11.3.0 和 `RVDS/ARM_CM4F` 端口，采用静态任务和静态队列，不引入 `heap_x.c`。

| 任务 | 优先级 | 职责 |
|---|---:|---|
| `BmsControl` | 5 | BQ 通信、采样、保护、MOS 和均衡 |
| `Soc` | 4 | CC 样本积分与 SOC 更新 |
| `Comm` | 3 | 两路串口接收、命令解析、遥测与 DMA TX 调度 |
| `Health` | 2 | 控制/通信心跳、IWDG、任务栈检查 |
| `AI` | 1 | Edge AI SOC 推理，非安全关键 |

DMA2 Stream7（USART1 TX）和 DMA1 Stream6（USART2 TX）在完成或错误中断中通知 `Comm` 任务继续发送，因此控制任务不会等待串口线路发送完成。

## MOS 工作模式

- `AUTO`：根据 OV、UV、OT、UT 等保护状态仲裁 MOS。
- `MANUAL`：串口命令可直接控制 CHG/DSG，适用于调试和人工操作。
- `FAULT_LOCKOUT`：BQ 通信或关键采样连续失败后关闭 FET、停止均衡，并拒绝重新打开 MOS，直到人工复位。

串口命令：`1` 状态、`2/3` DSG 开/关、`4/5` CHG 开/关、`6` 切回 AUTO、`7` 输出 AI SOC。

## 构建

使用 Keil MDK-ARM（ARMCC 5.06）打开 `USER/project.uvprojx` 并构建目标 `BMS_F407_BQ_RTOS`。当前代码构建记录见 `build_freertos.log`。

详细的任务划分、资源所有权、优先级约束与验收项见 [FreeRTOS 移植文档](doc/FreeRTOS_MIGRATION.md)。

## 硬件验证提示

代码编译通过不等于已完成目标板验证。烧录后应重点验证：BQ 通信异常进入锁定态、MOS 保护动作、连续串口/DMA 发送、控制或通信任务失效时的 IWDG 复位，以及任务栈水位。
