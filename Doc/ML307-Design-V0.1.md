# ML307 MQTT 通信中间件详细设计

**V0.1 · 设计评审稿 · 2026-12-13**　适用 HC32L196、FreeRTOS、ML307 系列。覆盖 Q1～Q65，含 Q16.1～Q16.5。

**核心约束**　平台通信任务独占 AT 会话。任何时刻只允许一个活动事务，等待结果期间仍须接收下行控制命令。发布结果必须区分“确定未发出”和“可能已交付”，后者由应用核对，避免重复结算。

### 设计依据与状态

R1～R3 为配套项目资料，R4～R6 为厂商手册。本仓库列出引用范围，不附原文。

| 索引 | 依据及适用范围 |
|---|---|
| R1 | 《当前软件需求与功能总结》 §2.5、COM-001～003、PWR-002～003、HMI-003 |
| R2 | 《主板微信通讯协议2021.8.18(1)》 §2.1～2.3、§4 |
| R3 | 《软件设计说明书 V0.1》 §6.2～6.4、§7.3、§8.1.3、§9.3 |
| R4 | Datasheet/MQTT用户手册_V6.7.0.pdf §1.1、§3.1～3.9、§4.2.1，具体能力以实装子型号和固件为准 |
| R5 | Datasheet/AT_Commands_Reference_Guide_4G_Series_V1.8.1.pdf §3、§6.3、§7、§8.1、§10.1 |
| R6 | Datasheet/DS_HC32L19x系列数据手册_Rev1.80.pdf §1.3，SRAM 32 KiB |
| R7 | [FreeRTOS Cellular Interface](https://github.com/FreeRTOS/FreeRTOS-Cellular-Interface) 的通信抽象、AT 事务与 URC 分发思路。项目自研精简实现，使用模组内置 MQTT，无完整 Socket 移植依赖 |

已确认项见[架构决策 0003～0010](adr/) 及本文接口约束。标注“建议”的细节为本稿补充，参数为联调初值。工作区已包含环形缓冲区源码，目标 UART 驱动尚未纳入。本文定义目标契约，尚未完成驱动对接、固件构建或样机测试。

## 1　组件与依赖

![组件依赖](diagrams/components.svg)

<a id="uml-components"></a>

```plantuml
@startuml
!pragma layout smetana
top to bottom direction
skinparam componentStyle rectangle
package "应用层" {
  [平台业务协议] as App
  [计量与充电控制] as Charge
  [持久化服务接口] as Store
}
package "通信中间件" {
  [Cellular 公共接口] as API
  [网络与 MQTT 策略] as Policy
  [ML307 适配器] as Modem
  [通用 AT 引擎] as AT
  [增量解析与 URC 分发] as Parser
  [Port 传输与时基] as Port
  [RX 环形缓冲区与错误锁存] as RX
  [Port 电源控制] as Power
}
[UART0 驱动] as Uart
[FreeRTOS] as OS
[GPIO] as IO
App --> Charge : 命令与业务结果
App --> Store : 订单与补报
App --> API : 请求与事件
API --> Policy
Policy --> Modem
Modem --> AT
Modem --> Power
AT --> Parser
AT --> Port
Port --> Uart : TX
Uart --> RX : cellular_rx_feed / cellular_rx_error
RX --> AT : 通信任务分批读取
Port --> OS
Power --> IO
@enduml
```

图中箭头表示调用依赖。平台协议和通信服务同属一个任务，业务帧校验、端口控制、计费和持久化分别由原组件承担。通信层不操作继电器，不解释订单号、端口或结束原因。网络故障不得阻塞本地保护和允许的离线试充。

| Middleware/Cellular/ 下的计划文件 | 职责 |
|---|---|
| Include/{cellular,cellular_types,cellular_config}.h | 唯一应用入口、公共类型及宏 |
| Core/cellular.c、cellular_internal.h、cellular_network.c、cellular_mqtt.c | 请求受理、三个状态机协调、连接策略、发布调度 |
| AT/{at_engine,at_parser,at_urc}.c 及同名头文件、at_transport.h | 通用事务、报文识别、注册与时基契约 |
| Modem/ML307/ml307.c、ml307.h、ml307_{at,network,mqtt,urc}.c | 模块启动、指令描述符、厂商响应与错误映射 |
| Port/cellular_port.h、cellular_port_{hc32,freertos}.c | 函数指针装配、驱动事件桥接、时基和快照同步 |
| Tests/mock_{transport,clock}.c、test_{at_engine,at_parser,ml307}.c | 注入字节流、时间、错误和模拟模块响应 |

**板级边界（R3 §6.3）**　UART0 由 ML307 独占，PA09 为 MCU TX，PA10 为 MCU RX。PB02 控制模块电源，PA12 控制 USIM 电源，PA11 标注未用。不得占用计量 LPUART0。Port 封装有效电平、上电顺序和保持时间。核对原理图与对应型号硬件手册前不写死延时或假定有独立复位脚。

## 2　单任务运行模型

**CELL-01**　静态创建一个 CellularContext_t，持有 AT、Modem、Network、MQTT 子上下文、调度器、状态快照和统计。各函数显式接收实例指针。仅平台通信任务修改协议状态，试验优先级 3，低于计量与充电控制 5、掉电保存阶段 4，高于面板 2 和常规持久化 1。UART 中断优先级按所用 FreeRTOS 移植的 FromISR 约束另行核对。

![通信任务活动图](diagrams/event-loop.svg)

<a id="uml-event-loop"></a>

```plantuml
@startuml
start
:装配 Port 和静态对象\n注册 URC 后冻结链表;
repeat
  :计算最近截止时间与健康报告期限;
  if (仍有待处理工作?) then (否)
    :等待通知位或期限到达;
  else (是)
    :本轮不阻塞;
  endif
  :读取停止请求和锁存的 RX 错误\n核对 TX 完成所属批次;
  if (接收流已损坏?) then (是)
    :废弃残帧并进入重新同步;
  else (否)
    :按预算分批读内部 RX 环 并分发完整报文;
  endif
  :检查截止时间并推进各状态机;
  :处理请求和取消，空闲时选择下一事务;
  :提交快照和完成事件，报告健康状态;
repeat while (系统调度运行中?) is (是)
stop
@enduml
```

**CELL-02**　任务通知位使用内部前缀 PORT_WAKE_，与对外事件分开。位 0～4 依次为 UART_RX、UART_TX_DONE、REQUEST、UART_ERROR、SHUTDOWN。ISR 先提交数据或错误记录，再通知任务。通知位可合并，不能用作计数器。任务唤醒后检查环形缓冲区、发送批次、错误锁存和请求队列。停止请求撤销联网意图，服务停止后任务保留等待下一次启动。

**CELL-03**　每次读取最多 64 B，建议每轮最多 4 批、处理 1 条普通请求，余量留到下一轮。按串口顺序结算匹配结果，再分发后续通知。截止时固定已到达的字节数，跨轮排完该批再裁决超时，新增输入不延长期限；同一事务只提交一次终态。堆积时不得带未读数据长睡。持续有数据时须测面板抖动，必要时设置有界让出窗口并复核 RX 余量。健康报告仅在事件循环完成有效检查后更新，即使离线也继续报告。最长等待小于系统监控期限，具体值由系统监控配置。

通信任务调用 `cellular_process()` 推进一步，返回最大等待毫秒数。存在可处理的接收积压时返回 0。每轮完成后在同一临界区更新 RAM 统计中的 worker_iterations 和 last_progress_tick。外部监控以独立时钟观察巡检次数是否推进，离线和停止时任务仍巡检。参见 [FreeRTOS 接入](HC32L196-Port.md)。

## 3　通用 AT 引擎

**AT-01**　每个静态只读描述符包含命令模板、预期信息行前缀、响应类型、响应与异步结果时限、解析和匹配函数。动态参数由 ML307 构造器写入限长缓冲区。截断、非法引号、换行及超限输入在发送前拒绝。活动事务保存描述符、阶段、起始时刻、连接 ID、可用的消息 ID、传输批次和结果。分段发送期间禁止插入其他指令。

![AT 事务状态](diagrams/at-transaction.svg)

<a id="uml-at-transaction"></a>

```plantuml
@startuml
!pragma layout smetana
[*] --> Idle
Idle --> Tx : 取得事务
Tx --> Prompt : 数据模式命令已发送
Prompt --> Data : 模块允许输入
Data --> Data : 本段完成且仍有剩余
Data --> Response : 末段完成
Tx --> Response : 普通指令发送完成
Response --> Async : OK 且还需异步结果
Response --> Done : 同步结果齐全或明确失败
Async --> Done : 匹配结果或明确拒绝
Tx --> Abort : 发送超时或失步
Data --> Abort : 发送超时或失步
Abort --> Resync : 驱动已释放源缓冲区\n且可发送普通指令
Prompt --> Abort : 提示超时或失步
Response --> Resync : 超时或失步
Async --> Resync : 结果超时或失步
Resync : 提交探测前原子丢弃积压并隔离通知
Resync : AT+CSQ 有效信息行及后续 OK
Resync --> Done : 探测成功
Abort --> Restart : 驱动已释放源缓冲区\n但数据输入可能未完成
Resync --> Restart : 探测失败
Restart --> Done : 本轮失步重启一次
Done --> Idle : 一次性提交结果
@enduml
```

**AT-02　增量解析。** 按实际读取长度消费字节，不依赖 UART 空闲间隔。跨批次保存行尾、引号、字段索引、半个 HEX 字节和分片长度。仅在等待提示符时识别数据输入提示。普通行超长后丢至可靠行边界；载荷错误时按可信长度排空，长度不可信则重新同步。绝不把残余载荷解释为新指令结果。

**AT-03　响应归属。** 先按活动阶段和完整字段语法识别同步信息行及终止行，再检查 URC。兼具通知和事务结果的消息同时更新状态并匹配事务。连接结果按连接 ID 和阶段匹配，订阅与 QoS 1 发布再匹配 mid。仅有 OK 不足以结束这些操作。对于提前到达的异步结果，建议在本事务内暂存并待标识齐全后核对，冲突则报告异常。未知 URC 计数，不结束当前事务。

**AT-04　静态侵入式链表。** 每个组件静态持有节点，字段为 prefix、handler、context、next。初始化注册前检查空指针、重复地址和重复前缀，失败保持原链表不变。按前缀长度降序插入，首个合法最长匹配生效。冻结后禁止增删，掉线及模块重启不重复注册。单个 `+MQTTURC:` 入口再按 conn、suback、publish、puback、timeout、drop 分发。回调仅作解析、状态更新及非阻塞投递，不递归启动事务。

**AT-05　失步处理。** 溢出、UART 硬件错误、帧破损或超时后停止新事务，作废残帧。先确认 TX 缓冲区已释放。每次尝试提交探测前，在同一个 RX 临界区丢弃积压并清除旧错误锁存，退出临界区后立即提交发送。驱动忙时保留原有期限，下次重新划定接收边界。探测期间隔离通知，只接受有效的 AT+CSQ 信息行和后续 OK 作为恢复依据。探测失败触发本轮失步的一次模组重启，未恢复时限速重试。进入未完成的数据输入模式后失步，直接重启。内部批次号只能过滤本地旧事件。接收边界之后到达的迟到响应若与探测响应完全相同，线路协议无法区分。不得仅凭迟到 OK 或复用的 mid 完成新请求。引擎不自动重试业务发布。

## 4　启动、在线判据与故障恢复

三个状态机共享 AT 调度器。下层失效立即撤销上层就绪标志，恢复时从最早失效层重建。下图为服务对外可见的聚合状态。

![联网生命周期](diagrams/lifecycle.svg)

<a id="uml-lifecycle"></a>

```plantuml
@startuml
!pragma layout smetana
[*] --> Off
Off --> Boot : Start
Boot --> Sim : AT 就绪
Sim --> Register : SIM READY
Register --> DataReady : 注册成功且数据上下文可用
DataReady --> Connect : 配置 MQTT
Connect --> Subscribe : conn 成功
Subscribe --> Online : 必要订阅全部成功
Online --> Backoff : MQTT 断开
Connect --> Backoff : 临时失败
Subscribe --> Backoff : 订阅失败
Backoff --> DataReady : 退避到期且网络可用
Online --> Register : 丢失注册
Online --> Sim : SIM 异常
Online --> Boot : 模块意外重启
Online --> Off : Stop 完成
note right of Boot
  所有活动状态均响应 Stop
  初始化等待超时不停止后台联网
end note
@enduml
```

| 阶段 | 适配器动作与完成条件 | 失败处理 |
|---|---|---|
| NET-01 模块启动 | 按板级时序供电，AT 同步、ATE0、AT+CMEE=2。用 ATI、AT+CGMR、AT+CGSN 记录型号、版本和 IMEI（R5 §3、§10.1） | 区分速率不匹配、尚未就绪、指令不支持和持续无响应。先重新同步，再决定是否电源循环 |
| NET-02 SIM | AT+CPIN? 返回 READY（R5 §8.1） | 无卡或锁卡时报告原因并低频复查，不猜测 PIN |
| NET-03 注册 | 启用支持的 CEREG 通知，AT+CEREG? 核对注册，AT+CSQ 记录信号（R5 §7.9、§6.3） | 未注册继续等待，拒绝注册记录原因。信号未知不得当作离线证据 |
| NET-04 数据 | 查询 AT+CGACT? 和 AT+CGPADDR 对应上下文，按运营商配置核对 APN、CID 与可用地址（R5 §7.4～7.5） | 按模块能力激活或等待自动激活。无数据上下文不发起 MQTT |
| NET-05 会话 | 配置后执行 AT+MQTTCONN，等待对应连接的 `+MQTTURC: "conn",0,0`（示例连接 ID 0，R4 §3.2、§3.9） | 临时失败退避，认证、证书或配置错误限频并报告，不反复复位 |
| NET-06 订阅 | AT+MQTTSUB 后核对连接、mid 及逐主题 suback。128 表示失败。授予 QoS 0 时报告降级并按平台准入策略处理（R4 §3.3） | 缺少必要订阅保持非在线。建议在未约定降级策略前拒绝降级上线 |
| NET-07 在线 | URC 为主，AT+MQTTSTATE 定期核对（R4 §3.7）。在线事件触发应用上报现状并检查补报 | 断开时先清在线与订阅标志，通知应用。仅 MQTT 失联则重建会话，注册丢失则退回注册阶段 |
| NET-08 停止 | 禁止新发布，取消待发请求，收敛活动事务，可通信时 AT+MQTTDISC（R4 §3.8），按硬件约束关闭，通知 STOPPED | 不能等待无限期。掉电处理优先执行 R3 §7.3，不等待网络确认 |

**NET-01～04 的 PC 配置。** Port 通过 `power_ready()` 表示已完成供电时序。PC 默认采用字符串宏 `CFG_CELLULAR_CID="1"`、`CFG_CELLULAR_APN="cmnet"`，仅接受匹配的 IP 上下文和可用 IPv4 地址，等待模组自动激活。集成时须按运营商修改。SIM 未就绪每 60 s 复查，注册和数据未就绪每 2 s 复查。查询命令时限为模拟初值。

**上电等待与后台联网分离。** 每次成功受理 Start 后，首次在线或 30 s 到期只发一次 INIT_DONE，携带在线或离线结果。若首次在线，先提交在线快照，再发 INIT_DONE 与 ONLINE，应用仅在 ONLINE 触发一次状态上报。超时后继续后台连接，重连只产生新的 ONLINE。应用按 R1 PWR-002～003 检查有效订单，保留设备锁定与端口禁用。网络灯连接中快闪、在线正常闪烁、离线常亮，由面板执行显示时序。

**恢复节奏。** 首次连接立即尝试。临时失败后依次等待 2、4、8、16、32、60 s，后续基准 60 s，加少量随机抖动。PC 初值按设备号和时钟生成 1～250 ms 伪随机抖动。TLS、认证及配置失败按 CFG_CELLULAR_CONFIG_RETRY_MS（60000 ms）复查。启动等待从通信任务首次处理 Start 算起，跨模组复位持续计时。连续在线 60 s 才清零连续失败计数。模块重启时废弃旧会话关联，保留冻结的 URC 表。不要把一次 SIM、基站或代理故障升级为整机复位。

## 5　MQTT 会话、消息交付与取消

### 5.1 配置和路由

应用提供独立配置，默认 Client ID 为平台注册设备号，IMEI 仅供诊断。连接参数在建连前设置，实际支持范围用目标固件核对（R4 §3.1、§4.2.1）。

| 配置 | 联调初值及约束 |
|---|---|
| 协议与保活 | MQTT 3.1.1，version=4，Keep Alive 120 s |
| 会话 | Clean Session=1，每次重连重新订阅。平台需重新下发仍有效的控制状态 |
| 重试 | reconn 次数 0，由 MCU 统一重连。retrans 额外重发次数 0，验证实际行为 |
| 传输 | TLS 启用，域名、端口、身份、凭据、证书配置由平台提供。校验失败报错，禁止自动回落到明文。日志屏蔽密码和含凭据的完整指令 |
| 编码与接收 | 示例 `AT+MQTTCFG="encoding",0,1,1`，cached=0。直接接收 publish URC。串口双向 HEX，平台收到二进制帧 |
| 下行 | 订阅 `/v1/device/{设备号}/rx`，请求 QoS 1。平台控制命令禁用 Retain，联调前清查历史保留消息 |
| 上行 | 发布到 `/v1/device/{设备号}/tx`，Retain=0。设备号须与认证身份一致（R2 §2.1） |

| 业务与 R2 章节 | QoS 初值 | 调度 |
|---|---:|---|
| 控制应答，含 §4.10、§4.11、§4.22 的 0x0C、0x0D、0x31 | 1 | 高。收到后优先向充电控制任务投递，控制执行结果决定业务应答 |
| 故障事件 §4.8、§4.23 的 0x0A、0xB2 | 1 | 紧急事件高，普通事件正常 |
| 开始、结束 §4.19、§4.16 的 0x20、0x16 | 1 | 正常，历史补报低 |
| 周期快照 §4.20 的 0x21 及普通诊断 | 0 | 低，周期快照只保留最新值 |

QoS 1 可能重复。应用须防止重复启停或重复扣费。旧协议缺少端到端订单号，不能仅凭端口号或 MQTT mid 判定两个订单相同。0x16 原协议所述模块代发、重试及平台确认逻辑须单独联调，通用 AT 固件不能被假定具备该业务能力。

### 5.2 流式收发

- **接收**　解析 `+MQTTURC: "publish",<connect_id>,<mid>,<topic>,<total_len>,<payload_len>,<payload>`（R4 §3.9）。核对当前会话、主题及长度，按实测单位转换。分片累计时保持连续性，先校验剩余容量再写入。禁止把 mid 当作唯一分片键，尤其是 QoS 0。交错且无法判明归属时废弃受影响消息并诊断。只有累计长度准确、HEX 合法、末尾没有半字节才触发 MESSAGE。

- **PC 接收约定**　模拟串口的两个长度字段暂按解码后的字节数计，主题带双引号，HEX 无引号。分片无偏移字段，只在同一会话、连接、主题、非零 mid 和总长度一致且连续时累计。mid 为零只接收单条完整消息。遇到交错或丢片通知时清除残帧，在独立完整消息或新会话恢复，错误累计到 `at_error_count`。同一标识下无提示丢片或交错无法仅靠串口字段辨别，联调需验证固件保证。

- **业务帧**　应用验证 SOP、LEN、CMD、RESULT、DATA、SUM，整帧长 LEN+2，至少 5 B。校验和为 LEN 至 DATA 末字节异或（R2 §2.3）。0x21 十端口长度为 5+1+10×8=86 B。网络回调只复制校验后的命令，不持有接收指针。非法帧不得触发控制动作。

- **发送**　使用 R4 §3.5 的 `AT+MQTTPUB=<connect_id>,<topic>,<qos>,0,0,<msg_len>`，省略 message 进入数据模式。确认模块可输入后，每次将最多 64 B 编为 128 个 HEX 字符，等待 TX_DONE 后复用。长度以实际数据计，不发送 C 字符串结束符。257 B 对应 514 个串口字符，分 5 段。手册对 HEX 的 msg_len 使用“转换后的长度”，用含 00、0D、0A 的向量抓包核对实际计数、输入提示和退出条件。返回的 +MQTTPUB 中 length 是 MQTT 报文长度，不能代替载荷字节数。

### 5.3 QoS 1 发布与并发下行

![QoS 1 发布时序](diagrams/publish.svg)

<a id="uml-publish"></a>

```plantuml
@startuml
autonumber
participant "平台业务协议" as App
participant "通信服务" as Cell
participant "AT 引擎" as AT
participant "ML307" as M
participant "MQTT 代理" as B
App -> Cell : Publish(id, topic, payload)
Cell -> Cell : 复制并入队
Cell --> App : ACCEPTED
Cell -> AT : 调度一个发布事务
AT -> M : AT+MQTTPUB 数据模式
M --> AT : 允许输入
loop 按 TX_DONE 推进
  AT -> M : HEX 数据段
end
M -> B : PUBLISH (QoS 1)
M --> AT : +MQTTPUB (连接, mid, 长度) / OK
AT --> Cell : MODEM_ACCEPTED
opt 等待确认时收到下行
  M -> AT : publish URC
  AT -> Cell : 完整二进制消息
  Cell -> App : MESSAGE
end
alt 收到匹配确认
  B --> M : PUBACK
  M --> AT : puback URC
  AT --> Cell : BROKER_ACKED
  Cell --> App : PUBLISH_DONE(id, OK)
else 掉线或确认超时
  AT --> Cell : 交付不确定
  Cell --> App : PUBLISH_DONE(id, DELIVERY_UNKNOWN)
end
@enduml
```

应用单独处理 BUSINESS_ACKED。QoS 0 在模块接受后完成，不产生 BROKER_ACKED。请求受理、模块接受及代理确认均不代表平台结算成功。

### 5.4 队列、背压与竞态

**MSG-01**　每次受理先校验在线、参数、ID 和配额，在短同步区预占槽位，复制后原子提交索引。提交失败回滚并同步返回错误。建议使用配置期固定主题表，槽位保存主题索引，避免每个请求额外复制同一主题；调用方归还缓冲区后仍须保证主题有效。4 槽中 1 槽高优先级专用。建议三级队列按 4∶2∶1 加权轮转，空队列跳过，事务中途不抢占。低优先级补报不能拖延应用投递停止命令。

**MSG-02**　每个已受理请求在本次运行中仅有一次最终通知。用 request_id 关联结果，建议保留 0 给无请求关联的状态事件，未结束 ID 禁止复用。唯一写者先锁定终态，释放不再被驱动引用的资源，再从稳定事件副本回调。同步拒绝无完成事件。迟到响应只计诊断。掉电后按持久化记录核对。

| 取消或离线发生点 | 处理与应用责任 |
|---|---|
| 尚未受理 | 离线返回 OFFLINE，池满返回 NO_RESOURCE。关键记录由应用保留 |
| 已排队 | Cancel 与出队在同一同步边界竞争。取消成功则标记不可调度，任务发一次 CANCELLED；离线时退回未发送项，释放槽位 |
| 已进入发送 | Cancel 返回 BUSY，不强行切断线路。若能证明未提交则报告失败，否则报告 DELIVERY_UNKNOWN |
| 模块已接受 | 无法撤回。QoS 1 缺失确认时保留结果未知，不自动重新投递 |
| 已终结 | 取消返回 NOT_FOUND，不再通知 |

**MSG-03**　R1 COM-003 要求新订单生效时清理同端口尚未交给模块的旧结束补报。应用持有端口、订单代次与 request_id 的映射，在新订单提交前取消排队项。已开始发送但模块尚未确认是竞态窗口，不能把 BUSY 当作已交付。建议在应用层串行核对旧记录与新订单提交，无法确定归属时标记待核对，联调确认平台处置。中间件不长期缓存离线消息。

## 6　C 接口契约

以下为可合并检查的 C11 声明。Start 和 Stop 也带请求 ID，便于统一关联完成事件。公共函数使用小写 cellular_ 前缀和下划线分词，类型沿用 Cellular…_t。已实现接口见 [cellular.h](../Middleware/Cellular/Include/cellular.h)。

```c
#include <stdint.h>
#include <stdbool.h>

typedef enum {
    CELLULAR_OK = 0,
    CELLULAR_ERR_INVALID_PARAM,
    CELLULAR_ERR_NOT_INITIALIZED,
    CELLULAR_ERR_BUSY,
    CELLULAR_ERR_NO_RESOURCE, 
    CELLULAR_ERR_OFFLINE,
    CELLULAR_ERR_UART,
    CELLULAR_ERR_RX_OVERFLOW,
    CELLULAR_ERR_AT_TIMEOUT,
    CELLULAR_ERR_AT_RESPONSE,
    CELLULAR_ERR_SIM,
    CELLULAR_ERR_NETWORK,
    CELLULAR_ERR_MQTT_CONNECT,
    CELLULAR_ERR_MQTT_AUTH,
    CELLULAR_ERR_MQTT_SUBSCRIBE,
    CELLULAR_ERR_MQTT_PUBLISH,
    CELLULAR_ERR_DELIVERY_UNKNOWN,
    CELLULAR_ERR_CANCELLED,
    CELLULAR_ERR_NOT_FOUND,
    CELLULAR_ERR_TLS
} CellularError_t;

typedef enum {
    CELL_OFF,
    CELL_BOOT,
    CELL_SIM,
    CELL_REGISTER,
    CELL_DATA_READY,
    CELL_CONNECT, 
    CELL_SUBSCRIBE, 
    CELL_ONLINE, 
    CELL_BACKOFF, 
    CELL_STOPPING
} CellularState_t;

typedef enum { 
    CELL_HIGH, 
    CELL_NORMAL, 
    CELL_LOW 
} CellularPriority_t;

typedef enum {
    CELL_NONE, 
    CELL_ACCEPTED, 
    CELL_MODEM_ACCEPTED, 
    CELL_BROKER_ACKED
} CellularDelivery_t;

typedef struct {
    const char *host, *client_id, *username, *password;
    uint16_t port, keep_alive_s;
    bool clean_session, tls_enabled;
} MqttConfig_t;


typedef enum
{
    CELL_NETWORK_UNKNOWN,
    CELL_NETWORK_REGISTERED,
    CELL_NETWORK_DATA_READY
} CellularNetworkStatus_t;


typedef struct {
    CellularState_t state;
    CellularError_t last_error;
    CellularState_t error_state;
    int32_t raw_error;
    CellularNetworkStatus_t network_status;
    uint8_t signal_quality;
    uint32_t reconnect_count, modem_reset_count, last_online_tick;
} CellularStatus_t;

typedef struct {
    uint32_t uart_rx_bytes, uart_tx_bytes, rx_overflow_count, rx_peak_usage;
    uint32_t at_timeout_count, at_error_count, unknown_urc_count;
    uint32_t mqtt_reconnect_count, publish_fail_count, tx_pool_peak_usage;
    uint32_t modem_reset_count;
    uint32_t worker_iterations, last_progress_tick;
} CellularStatistics_t;

typedef enum {
    CELLULAR_EVT_INIT_DONE, 
    CELLULAR_EVT_ONLINE, 
    CELLULAR_EVT_OFFLINE,
    CELLULAR_EVT_MESSAGE, 
    CELLULAR_EVT_PUBLISH_DONE,
    CELLULAR_EVT_MODEM_RESET, 
    CELLULAR_EVT_ERROR, 
    CELLULAR_EVT_STOPPED
} CellularEventType_t;

typedef struct {
    CellularEventType_t type;
    uint32_t request_id;
    CellularError_t result;
    int32_t raw_error;
    CellularDelivery_t stage;
    CellularError_t cause;
    CellularState_t error_state;
    const char *topic;
    const uint8_t *payload;
    uint16_t length;
} CellularEvent_t;

typedef void (*CellularEventCallback_t)(const CellularEvent_t *event,
                                        void *context);
CellularError_t cellular_init(const MqttConfig_t *cfg, const char *rx_topic,
                              const char *tx_topic, CellularEventCallback_t cb,
                              void *context);
CellularError_t cellular_start(uint32_t request_id);
CellularError_t cellular_stop(uint32_t request_id);
CellularError_t cellular_publish(const char *topic, const uint8_t *payload,
                                 uint16_t length, uint8_t qos,
                                 CellularPriority_t priority, uint32_t request_id);
CellularError_t cellular_cancel(uint32_t request_id);
CellularError_t cellular_get_status(CellularStatus_t *out);
CellularError_t cellular_get_statistics(CellularStatistics_t *out);
```

| 接口或事件 | 调用契约 |
|---|---|
| Init | 启动前单次调用。装配静态 Port，校验并保存配置和主题，注册回调。建议配置字符串复制进有界静态区，超限明确失败。回调和上下文由调用方在服务全生命周期内保持有效，跨 Stop 和 Start 继续使用 |
| Start / INIT_DONE | 受理后异步执行，首次在线返回 OK，等待超时返回 OFFLINE。建议重复启动返回 BUSY，停止打断尚未完成的启动时返回 CANCELLED |
| Stop / STOPPED | 服务停止请求独立于发布槽位。停止过程拒绝新请求，先结清受理项再回调一次 STOPPED。建议重复停止同步拒绝 |
| Publish / PUBLISH_DONE | 允许应用任务非阻塞提交。只接受已配置发布主题、QoS 0 或 1、有效优先级及 1～257 B 载荷。result 为终态，stage 为最后能证明的交付阶段 |
| Cancel | 仅针对排队发布，返回取消操作结果。原发布的终态仍由 PUBLISH_DONE 通知 |
| ONLINE / OFFLINE | 仅状态边沿通知。首次启动超时以 INIT_DONE 为准，持续离线不重复刷屏 |
| MESSAGE | topic 以 NUL 终止，payload 按 length 读取。仅回调内有效。禁止阻塞、递归调用 AT 或保存借用指针 |
| MODEM_RESET / ERROR | 携带归一错误与原始码。诊断通知不替代请求最终通知 |
| GetStatus / GetStatistics | 在短临界区内复制一致快照，返回后再处理。last_online_tick 约定为本次启动以来的毫秒值，信号质量保留 CSQ 原始值。统计在 RAM 中累计，掉电清零，不写 EEPROM |

所有回调由通信任务执行，临界区内禁止调用用户代码。应用任务可提交请求和读取快照，ISR 只调用驱动桥接接口。错误按传输、AT、SIM、网络、MQTT 分层映射，保留模块原始原因和发生阶段。已可能交付的发布优先返回 DELIVERY_UNKNOWN，并保留根因供诊断。

停止时先核对本轮已收到的完整发布确认，再结清发布请求。缺失确认且整帧已交给 UART 时，结果为 DELIVERY_UNKNOWN。同步且已连接时发送 MQTTDISC，等待 OK 和当前连接的本地主动断开通知，超时后执行有界中止。断开故障另发 ERROR，STOPPED 仅表示服务已停。error_state 记录故障发生时的服务状态，PUBLISH_DONE 的 cause 保留交付未知的根因。驱动隔离期间保留原发送区，重新启动须等待匹配的释放证据。

### 6.1 Port 与内部接口

```c
typedef enum {
    AT_TRANSPORT_OK, 
    AT_TRANSPORT_BUSY, 
    AT_TRANSPORT_ERROR
} AtTransportStatus_t;

typedef struct {
    AtTransportStatus_t (*write)(const uint8_t *data, uint16_t length, uint32_t batch);
    bool (*tx_done)(uint32_t batch);
    AtTransportStatus_t (*abort_tx)(uint32_t batch);
    AtTransportStatus_t (*rebuild)(void);
} AtTransport_t;

uint16_t cellular_rx_feed(const uint8_t *data, uint16_t length);
void cellular_rx_error(uint32_t errors);

typedef struct {
    uint32_t (*get_time_ms)(void);
} AtClock_t;

typedef struct {
    void (*set_power)(bool enable);
    void (*set_sim_power)(bool enable);
    bool (*power_ready)(void);
    int32_t (*verify_tls_profile)(const char *host);
} ModemControl_t;

typedef struct AtEngine AtEngine_t;
typedef struct AtParser AtParser_t;
typedef struct MqttManager MqttManager_t;
typedef struct AtUrcNode {
    const char *prefix;
    void (*handler)(const uint8_t *data, uint16_t length, void *context);
    void *context;
    struct AtUrcNode *next;
} AtUrcNode_t;

bool At_UrcRegister(AtEngine_t *engine, AtUrcNode_t *node);
void AtParser_Feed(AtParser_t *parser, const uint8_t *src, uint16_t length);
void AtEngine_Process(AtEngine_t *engine, uint32_t now_ms);
void MqttManager_Process(MqttManager_t *mqtt, uint32_t now_ms);
```

- **TLS 配置**　平台在上电后为模组 TLS 上下文 0 配置可信链和主机名校验。每次建连前，通信任务调用非阻塞的 `verify_tls_profile(host)`。仅在该配置已核实时返回 0。缺少钩子或返回非零时报告 CELLULAR_ERR_TLS，禁止发送认证指令。SSL 开关仅选择配置，服务端证书由模组在握手时校验。conn=3 表示连接被拒，归为 MQTT_AUTH 并保留原值，不能据此区分具体认证原因。连接索引在同一供电周期内轮换，模组断电时 Port 须清除残留输入。相同索引及 mid 重用时，线上完全相同的旧报文无法靠本地代次区分，实机需验证会话清理和延迟上界。

**PORT-01**　传输、时基与硬件控制各用一张 static const 函数指针表，初始化时注入。通用 AT 层只依赖前两者。MCU、DMA 和 FreeRTOS 头文件仅在适配实现使用。现有驱动若按部分长度受理，Port 必须内部跟踪已发送偏移，严禁将部分受理映射为可整段重试的 BUSY。

- **PORT-02**　write 返回 OK 表示整段受理，BUSY 表示零字节受理，ERROR 表示请求失败。TX_DONE 说明本段发送完成且驱动不再访问源数据。驱动仅报告 DMA 搬运结束时，另核实 UART 线路空闲后再断电或切换波特率。

- **PORT-03**　TX 超时先冻结缓冲区并请求 abort_tx。仅当返回 OK 明确保证停止访问，或已收到对应批次的停止完成证据，才释放。BUSY 继续等待至中止期限，ERROR 或超期则重新初始化 UART。仍不能证明已停用时隔离缓冲区并报告故障，禁止无限循环复位。重新发送前清旧中断和旧通知，使用发送代次核对迟到事件。tx_done 仅消费指定代次的完成证据。中止等待 CFG_CELLULAR_ABORT_MS 初值 100 ms，rebuild 仅在返回 OK 时证明可释放。

- **PORT-04**　中间件静态持有 RX 环（有效容量 1024 B，另留一个空槽）。单一生产者可在 ISR 或任务中调用 `cellular_rx_feed`。函数立即复制能容纳的前缀，发布写索引并返回接收字节数，调用后源数据可复用。短写时丢弃剩余新字节并锁存溢出。硬件错误由 `cellular_rx_error` 按位锁存，32 位掩码由平台定义，零值无效。硬件错误位与短写溢出分别锁存。Port 以 `rx_lock()` / `rx_unlock(state)` 保护复制、索引发布和锁存读写，退出时恢复进入前的中断状态。入口不阻塞、不解析、不分配内存。调用者在提交字节或错误后按调用上下文通知通信任务，即使满环接收零字节也须通知。仅通信任务消费数据、原子取走错误并采样 `rx_peak_usage`。多次短写合并至同一锁存时，`rx_overflow_count` 增加一次。短写与硬件错误一同取走时优先报告 RX_OVERFLOW，有硬件掩码时保留在 `raw_error`。断电时清除环及错误锁存。

- **PORT-05**　毫秒时基使用无符号差值 `(uint32_t)(now - start) >= timeout`。限制检查间隔与时限，确保不会跨过整个回绕周期才检查。tick 非 1 ms 时由 Port 做带宽足够的换算与回绕处理，等待时间向上取整。单元测试替换时钟，禁止靠真实睡眠验证超时。

## 7　参数和 RAM 预算

默认值为初始联调配置。标有“建议”的数值尚未实测。连接地址、凭据、板级时序和各 AT 指令超时单独配置，不能用上电等待预算代替指令完成时限。

| 参数 | 默认值 | 说明 |
|---|---:|---|
| CFG_CELLULAR_UART_BAUD | 115200 | bit/s，8N1。R2 §2.2 原值 9600，先核实模块启动速率 |
| UART RX 有效容量 | 1024 | B，另留一个空槽 |
| CFG_CELLULAR_RX_BATCH_BYTES | 64 | B，栈内暂存 |
| CFG_CELLULAR_RX_BATCH_LIMIT | 4 | 建议每轮最多读取批数 |
| CFG_CELLULAR_AT_CMD_BYTES | 256 | B，含指令终止符，长认证参数须检查构造长度 |
| CFG_CELLULAR_AT_LINE_BYTES | 256 | B，普通行及元数据的初值，载荷另行流式处理 |
| CFG_CELLULAR_FRAME_BYTES | 257 | B，二进制完整帧上限 |
| CFG_CELLULAR_HEX_CHUNK_BYTES | 128 | B，每段编码最多 64 B 原始数据 |
| CFG_CELLULAR_TX_SLOTS | 4 | 个，含活动发布 |
| CFG_CELLULAR_TX_HIGH_RESERVED | 1 | 个，高优先级专用 |
| CFG_CELLULAR_HEALTH_MS | 100 | 巡检最大等待毫秒，按系统监控期限调整 |
| CFG_CELLULAR_STOP_MS | 1000 | 主动断开总等待毫秒，另计 UART 中止期限 |
| CFG_CELLULAR_TASK_PRIORITY | 3 | FreeRTOS 任务优先级 |
| CFG_CELLULAR_TASK_STACK_WORDS | 512 | 个 StackType_t，按每元素 4 B 估算 |
| CFG_NET_INIT_TIMEOUT_MS | 30000 | ms，R3 §8.1.3，上电初始化等待上限 |
| CFG_CELLULAR_INIT_TIMEOUT_MS | 30000 | ms，启动等待上限 |
| CFG_CELLULAR_REG_WAIT_MS | 2000 | ms，注册中查询周期 |
| CFG_CELLULAR_REG_CHECK_MS | 60000 | ms，已注册时核对周期 |
| CFG_CELLULAR_CSQ_MS | 30000 | ms，信号查询周期 |
| CFG_CELLULAR_MQTT_CHECK_MS | 60000 | ms，会话核对周期 |
| CFG_CELLULAR_BACKOFF_BASE_S | 2 | s，退避基数 |
| CFG_CELLULAR_BACKOFF_CAP_S | 60 | s，退避基准上限 |
| CFG_CELLULAR_STABLE_S | 60 | s，连续在线清零失败计数的门槛 |
| CFG_CELLULAR_KEEPALIVE_S | 120 | s，MQTT 保活 |
| CFG_STATUS_REPORT_INTERVAL_S | 45 | s，应用层 0x21 周期，R2 §4.20 要求 30～60 s |
| CFG_CELLULAR_RAM_BUDGET_BYTES | 8192 | B，含复用驱动及任务栈 |

### 7.1 静态内存分项

| 项目 | 字节 | 计入范围 |
|---|---:|---|
| UART RX | 1029 | 1024 B 有效容量、1 B 空槽及 4 B 索引，对齐另核 |
| UART TX | 256 | 底层预留 |
| AT 命令及普通响应行 | 512 | 各 256 |
| HEX 暂存 | 128 | 单段发送 |
| MQTT RX | 257 | 单个完整帧 |
| MQTT TX | 1072 | 4 × 268，按每槽 8 B 元数据、257 B 载荷及对齐 |
| URC 节点 | 256 | 16 × 16，32 位指针假设 |
| 状态机及统计 | 768 | 上下文预留，含 4 B 硬件错误掩码和 1 B 短写锁存，再核实际对齐 |
| 配置与主题 | 512 | 固定主题及参数预留 |
| 队列及控制对象 | 512 | 索引、请求、同步及任务控制结构预留 |
| 任务栈 | 2048 | 含批量读取临时数组 |
| **合计** | **7350** | **距 8192 B 尚余 842 B** |

上述差额不是实测空闲空间。必须核对结构体对齐、驱动私有对象、主题归属及栈峰值。运行期间不调用动态分配。按 8N1 每字节 10 位，115200 bit/s 时 1024 B 从空到满约 88.9 ms，514 个 HEX 字符约 44.6 ms，均未计 AT 包头与调度间隙。用最大不可服务时间、剩余空间及突发量校验，不能将 88.9 ms 当作固定调度周期。

## 8　验证计划与验收条件

以下列出验收目标，PC 测试不覆盖样机与平台验收。PC 测试用可控时钟、假串口和事件记录器，逐条检查事件顺序、请求 ID、最终通知数、资源回收及未预期的串口写入。样机测试保存固件标识、脱敏日志、串口时间戳、代理侧报文及运行统计。

| ID / 层级 | 输入或故障注入 | 通过条件 |
|---|---|---|
| V01 单元 | 同一 URC 节点和前缀分别重复注册，混排长短前缀，冻结后再注册 | 拒绝非法注册，链表无环，最长合法前缀命中一次 |
| V02 单元 | 逐个字节切分，CR/LF 间断、粘包、缓冲区回绕，载荷含 00、0D、0A、引号、逗号 | 各种切分得到完全一致的二进制消息和事件顺序 |
| V03 单元 | 输入 257 B、258 B、非法 HEX、奇数位、超长行、错主题、交错分片 | 合法最大帧一次交付，异常输入零业务交付，无越界，后续合法帧恢复 |
| V04 单元 | 起始 0xFFFFFFF0，超时 32 ms，推进到 0x0F 和 0x10 | 前者未到期，后者恰好到期，仅触发一次 |
| V05 组件 | CSQ 信息行前插入 publish，OK 与异步结果交错，旧事务 OK 迟到，SUBACK 紧跟下行，恢复探测收到无效 CSQ | 先通知上线再交付首条下行，无效 CSQ 不恢复同步，当前事务仅凭正确结果完成，旧 OK 不误配 |
| V06 组件 | 注入错误连接索引和 mid，conn 成功后分别注入 suback=128 和降级 0，随后重连并成功订阅 | 首次不在线，重新订阅成功后通知 ONLINE，旧会话 mid 不结束新发布 |
| V07 组件 | 30 s 无网、锁定标志有效，后续恢复在线并稳定 60 s | 每次启动仅一次 INIT_DONE，保留锁定，后台重连，在线后失败计数清零 |
| V08 组件 | 3 个普通发布占槽后提交普通及高优先级请求，再提交第 5 个请求 | 普通请求不能占保留槽，高优先级可占，满池明确拒绝。未受理项无回调 |
| V09 组件 | 并发取消、出队、断线、满池 Stop、断开超时及重启，模拟用户返回后改写原载荷 | 发送副本不变，每个已受理 ID 仅一次终态，空闲后全部槽位可复用 |
| V10 集成 | 发 86 B、257 B 二进制帧，抓取 AT、HEX 和代理端载荷 | 分别对应 172、514 个 HEX 字符，代理端逐字节一致。最大帧分五段，无额外 NUL |
| V11 故障 | 在 TX 中途超时，abort 返回 BUSY 或 ERROR，再注入旧 TX_DONE | 确认停止前不覆盖发送区，旧事件不推进新事务。重建失败隔离缓冲，仅匹配的完成证据可解除隔离 |
| V12 故障 | 验证回绕后可存满 1024 B，再写 1 B 触发溢出；已有 1000 B 时馈入 50 B，仅接收前 24 B，丢弃后 26 B；分别注入单独的 UART 错误和伴随溢出的 UART 错误，并注入含原始 NUL 的破损行 | 检查峰值、实际接收字节数、短写计数、溢出优先级和硬件错误掩码。残帧零交付。进入探测前积压的有效响应和迟到 OK 无效，边界后有效 AT+CSQ 信息行及后续 OK 恢复。探测失败触发一次模组重启，探测恢复和重启后均能交付合法 MQTT 消息 |
| V13 故障 | QoS 1 发布后模块掉电、PUBACK 丢失、停止前已到与停止后迟到的确认，PUBACK 紧跟断线，截止时确认位于 256 B 积压之后 | 已收到匹配确认保留代理确认阶段，截止快照外的确认不延长等待，结果未知不被误报为成功或自动重发。QoS 0 不伪造代理确认 |
| V14 集成 | 错误凭据、TLS 配置检查失败、不可验证证书、断网、拔除测试 SIM 或模拟 SIM 错误、注册拒绝、错误 APN/CID、未激活和无效地址，CPIN 查询期间迟到的地址行，发布时 CME 错误 | 旧地址不能使 SIM 就绪，保留发布、SIM 和注册原因，数据可用前禁止建连，区分失败层级，限频恢复，无明文回退、无凭据日志，正常离线不触发看门狗 |
| V15 系统 | 十端口同时结束并补报，插入停止与锁定命令，随后同端口新订单生效 | 优先向控制任务投递，待发旧记录取消，已进入发送的记录可追踪。实测控制延迟与面板抖动 |
| V16 系统 | 资源满载下读取链接映射、队列峰值和栈高水位 | 通信静态预算 ≤8192 B，无越界、栈溢出和正常负载下的 RX 丢失。记录最小剩余栈并评审裕量 |
| V17 长稳 | 72 h 周期上报、下行、反复断网重连，末尾清空工作队列 | 无异常复位、死锁或槽位泄漏，URC 节点数不增长，受理数等于终态数。注入错误与统计可对应 |
| V18 监控 | 并发读取巡检统计，分别保持离线健康循环和模拟任务卡死，注入超过 256 B 的积压 | 健康循环持续推进，积压时零等待，卡死在系统监控期限内被识别 |

## 9　联调关闭条件与决策追溯

| 尚待核实 | 关闭依据 |
|---|---|
| 板级与复位 | 实装子型号、固件、PB02/PA12 极性与顺序、关机要求、UART 启动速率及切换记录 |
| 驱动 | 现有 UART 和环形缓冲区接口对照表，TX 完成与中止证据、有效容量、溢出报告和 ISR 同步测试 |
| 模块 | 各指令最长响应、输入提示和退出、HEX 长度口径、URC 分片及自动重连关闭验证。按结果填写逐指令超时表 |
| 平台 | 域名和 TLS 证书验证、身份规则、QoS 授权、保留消息清理、重连状态同步、0x16 业务确认及幂等规则 |
| 系统 | 最大允许控制延时、面板抖动和健康监控期限，由系统联调给出验收门槛。记录各高水位及 72 h 测试报告 |

| 确认轮次 | 已确认内容 | 对应位置 |
|---|---|---|
| Q1～Q6 | 内置 MQTT、可替换适配器、业务隔离与独立测试 | ADR-0003，§1、§8 |
| Q7～Q13 | 单任务、异步事务、静态资源 | ADR-0004，§2 |
| Q14～Q21，含 Q16.1～5 | 通用 AT、静态链表、HEX 和失步恢复 | ADR-0005，§3 |
| Q22～Q30 | 生命周期、在线判据与后台恢复 | ADR-0006，§4 |
| Q31～Q39 | MQTT、优先级、交付边界 | ADR-0007，§5 |
| Q40～Q47 | 串口目标、分段编码与 RAM | ADR-0008，§5、§7 |
| Q48～Q56 | Port、上下文和目录 | ADR-0009，§1、§6 |
| Q57～Q65 | 错误、事件、并发、取消、TX 中止、统计、健康度与测试 | §2、§5.4、§6、§8 |
