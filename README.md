# ML307 FreeRTOS Middleware

面向 HC32L196 和 ML307 的蜂窝通信中间件设计。采用 FreeRTOS 单任务事件循环、非阻塞 AT 引擎和模块内置 MQTT，复用 UART 驱动及环形缓冲区。

[详细设计 V0.1](Doc/ML307-Design-V0.1.md) · [文档索引](Doc/README.md) · [架构决策](Doc/adr/) · [图纸](Doc/diagrams/)

## PC 构建与测试

安装 Make、POSIX Threads 和支持 C11 的编译器，在仓库根目录执行以下命令。

```sh
make clean test
```

默认使用 cc，可用 `make clean test CC=clang` 指定编译器。生成的 `build/test` 使用可控毫秒时钟、模拟 UART、供电控制和事件记录器。测试将同步超时设为 32 ms，以验证 V04 回绕边界。目标板工具链与实测结果待确认。

应用调用 [cellular.h](Middleware/Cellular/Include/cellular.h) 的小写 `cellular_` 接口。平台提供 [cellular_port.h](Middleware/Cellular/Port/cellular_port.h) 中的静态绑定，由通信任务独占调用 `cellular_process()`。目标任务循环与监控接入见 [FreeRTOS 适配记录](Doc/HC32L196-Port.md)。C 代码按 [.clang-format](.clang-format) 使用 Allman 大括号及四空格缩进。
