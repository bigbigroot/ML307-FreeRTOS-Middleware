# PC 与目标 Port 共用 UART RX 环形缓冲区实现

为让 PC 测试覆盖目标接收路径的回绕和满缓冲行为，将 Middleware/Uility 更名为 Middleware/Utility，采用独立于 MCU SDK 的 C11 实现。保留现有环形缓冲区 API，首版通过复制接口接收数据。中间件静态持有 RX 环，平台从单一 ISR 或任务调用 `cellular_rx_feed` 提交字节，调用 `cellular_rx_error` 报告硬件错误，随后通知通信任务。此约定取代 ADR-0009 中驱动记录溢出的职责，移除传输表的 read、available 和 take_errors 回调，不新增独立的 UART RX 适配模块。Port 负责平台相关同步及索引发布顺序。

空间不足时只写入能容纳的前缀，丢弃其余新字节并锁存溢出，按 [ADR-0009](0009-cellular-port.md) 作废残帧并恢复同步。

[ADR-0008](0008-cellular-memory.md) 的 1024 B 指有效容量。另计两个 16 位索引和一个空槽，通信预算增至 7350 B，实际对齐开销由目标链接映射复核。
