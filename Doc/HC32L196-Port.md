# HC32L196 与 FreeRTOS 适配记录

[工单 #12 对应的设计约束](ML307-Design-V0.1.md#61-port-与内部接口)见 PORT-01～05、[ADR-0004](adr/0004-cellular-event-loop.md) 与 [ADR-0009](adr/0009-cellular-port.md)。

## 已验证的 FreeRTOS 边界

在根目录执行 `make clean test`。PC 测试以 128 Hz 模拟 32 位 tick 回绕、毫秒余数累计、等待向上取整、零等待和通知位合并。测试中的内核替身仅用于主机目标。

另用 Apple Clang 16.0.0、FreeRTOS Kernel V11.3.1 的 GCC ARM_CM0 头文件和候选配置（32 位 tick、1000 Hz、启用任务通知及获取当前任务句柄）完成桥接文件的 ARM 对象编译。`RT` 指向外部 FreeRTOS 目录，包含 `Config/FreeRTOSConfig.h` 和 `FreeRTOS-Kernel/`。

```sh
mkdir -p build
clang --target=arm-none-eabi -mcpu=cortex-m0plus -mthumb -ffreestanding -std=c11 \
  -IMiddleware/Cellular/Include -I"$RT/Config" -I"$RT/FreeRTOS-Kernel/include" \
  -I"$RT/FreeRTOS-Kernel/portable/GCC/ARM_CM0" \
  -c Middleware/Cellular/Port/cellular_port_freertos.c -o build/port.o
```

该检查只覆盖一个编译单元。整机工具链与构建命令待目标工程确认，未链接或烧录固件。

## 接入平台通信任务

1. 将 [FreeRTOS 桥接文件](../Middleware/Cellular/Port/cellular_port_freertos.c) 加入工程。平台提供静态 `cellular_port`，其 `wake` 绑定 `cellular_freertos_wake`，时钟绑定 `cellular_freertos_time_ms`。时钟仅由通信任务采样，每个 tick 回绕周期至少一次。平台另提供短临界区、UART 与电源控制。
2. 在常驻通信任务中调用一次 `cellular_freertos_bind()`，之后才开放请求和 UART 中断。该任务独占通知索引 0。普通请求和停止均通过 REQUEST 唤醒，任务检查实际停止请求。不得删除或更换任务。
3. ISR 先调用 `cellular_rx_feed` 提交数据、调用 `cellular_rx_error` 报告硬件错误或记录 TX 完成批次，再调用 `cellular_freertos_notify_isr`。只在移植层允许的中断优先级调用。板级绑定的 `rx_lock()` 和 `rx_unlock(state)` 须覆盖通信任务和唯一 UART 生产者，按调用上下文保护 RX 环及错误锁存，保证数据写入先于索引发布，并恢复进入前的中断状态。通知位可以合并，TX 批次由驱动保存，RX 字节由中间件保存，溢出时也须通知。
4. 初始化后在该任务内调用 `cellular_freertos_run()` 常驻循环。每轮把 `cellular_process()` 返回的毫秒数传给 `cellular_freertos_wait()`，可处理积压时为零。中间件从内部 RX 环读取占用量。停止后保留任务。
5. 外部监控任务周期读取 `cellular_get_statistics()`，用自身时钟判断 `worker_iterations` 持续不变的时长。系统期限应覆盖 `CFG_CELLULAR_HEALTH_MS`、tick 舍入、调度延迟和单轮处理开销。通信任务时钟仅用于诊断，卡死后这一时钟可能不再更新。

## 实机阻塞与取证清单

当前没有可用目标板串口或样机记录。候选工程的模组专用 UART/DMA 绑定仍是占位文件。板级 UART 源码区分 DMA 搬运结束与 UART 发送完成，中止时可能要求重新初始化。RX 馈入接口及溢出通知尚待对接。以下各项均待实测。

| 检查项 | 待取得的证据 |
|---|---|
| 板卡与固件 | 确认目标工程版本、编译器、完整构建命令、原理图、模组子型号、固件、启动波特率。记录 PB02、PA12 极性与时序，核对 PA09、PA10 的 UART0 独占及计量 LPUART0 不受影响 |
| 中断与容量 | 记录中断优先级及 FreeRTOS 配置，实测 RX 环有效容量和峰值。合并多个通知、跨环回绕后比对逐字节接收结果 |
| V11 | 记录提交长度、受理长度、批次、DMA 完成、线路空闲及停止访问时间。注入部分受理、中止忙、失败、迟到中断，验证旧批次不推进新发送，重建失败保持缓冲隔离 |
| V12 | 注入 UART 错误与 RX 溢出。记录锁存错误、统计增量与恢复查询，验证残帧零交付，后续合法帧恢复 |
| 重复启动 | 至少两轮上电、AT 同步、停止，按请求 ID 核对 STOPPED 次数。保留时间戳、方向、阶段、批次和结果，移除凭据、设备标识与业务载荷 |
