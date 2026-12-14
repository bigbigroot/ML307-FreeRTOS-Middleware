# ML307 通信中间件文档

先读 [详细设计 V0.1](ML307-Design-V0.1.md)。第 3～5 章说明 AT 事务、断线恢复与 MQTT 交付边界，第 6 章定义 C 接口，第 7 章列出静态资源预算，第 8 章给出 18 个待执行的验收场景。

[实施规格草稿 V0.1](ML307-Spec-V0.1.md) 汇总用户故事、实现决策与验收范围。

## 架构决策

- [0003 · 采用 ML307 内置 MQTT 和可替换的蜂窝通信适配层](adr/0003-ml307-mqtt-middleware.md)
- [0004 · 平台通信任务独占蜂窝通信会话](adr/0004-cellular-event-loop.md)
- [0005 · 通用 AT 引擎按描述符执行事务，重试由上层决定](adr/0005-at-engine.md)
- [0006 · MCU 统一管理 ML307 生命周期与 MQTT 重连](adr/0006-cellular-lifecycle.md)
- [0007 · MQTT 直接接收、异步发布与交付边界](adr/0007-mqtt-delivery.md)
- [0008 · 蜂窝通信采用流式 HEX 编解码与固定容量消息池](adr/0008-cellular-memory.md)
- [0009 · 通过 Port 层复用 UART 和环形缓冲区](adr/0009-cellular-port.md)
- [0010 · PC 与目标 Port 共用 UART RX 环形缓冲区实现](adr/0010-uart-rx-ring.md)

## 图纸

- [组件依赖](diagrams/components.svg) · [内嵌 PlantUML](ML307-Design-V0.1.md#uml-components)
- [通信任务活动图](diagrams/event-loop.svg) · [内嵌 PlantUML](ML307-Design-V0.1.md#uml-event-loop)
- [AT 事务状态](diagrams/at-transaction.svg) · [内嵌 PlantUML](ML307-Design-V0.1.md#uml-at-transaction)
- [联网生命周期](diagrams/lifecycle.svg) · [内嵌 PlantUML](ML307-Design-V0.1.md#uml-lifecycle)
- [QoS 1 发布时序](diagrams/publish.svg) · [内嵌 PlantUML](ML307-Design-V0.1.md#uml-publish)

详细设计内嵌完整图源。修改后同步对应的 .puml 文件。图源采用 UTF-8，可在 diagrams 目录运行 `java -jar /path/to/plantuml.jar -charset UTF-8 -tsvg -nometadata *.puml` 更新预览。

## 适配前核对

确认 ML307 子型号、固件版本、串口启动速率和板级电源时序。对接 UART 时先验证整段发送、取消发送、RX 溢出通知及环形缓冲区可用容量，再进行 MQTT 联调。平台协议、项目原始需求和厂商手册仅作引用，未随仓库分发。

[HC32L196 与 FreeRTOS 适配记录](HC32L196-Port.md)列出桥接文件编译命令和实机待验证项。
