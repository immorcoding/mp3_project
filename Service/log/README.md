# Service_Log

Service_Log 将多个普通任务的短日志文本汇集到静态消息块池，并由 Log task 顺序转交给 `Components/log`。它解决多任务生产与单一输出消费者之间的同步，不取代日志核心的格式化和 USB 输出能力。

## 公开 Interface

- `Service_Log_Init()`：创建 free queue、ready queue 并归入全部静态消息块；
- `Service_Log_Post()`：非阻塞投递一条已格式化的文本；
- `Service_Log_Consume()`：由 Log task 推进输出，并至多转交一个 ready 消息；
- `Service_Log_GetDropStats()`：读日志丢失累计（DIAG-6、#204），任意普通任务可调；供 Monitor 的 `Health` 行。`ServiceDropped` 是 `Service_Log_Post()` 没能交给 Log task 的条数（消息池满返回 `SERVICE_BUSY`、队列转移失败、文本过长），多个生产者任务在临界区内自增；`CoreDropped` 是 `LOG_StatsTypeDef.DroppedCount`（核心队列溢出或发送错误）的副本，由 Log task 在每次 `Service_Log_Consume()` 里刷新，所以调用者不碰只许 Log task 访问的日志核心（DIAG-1）。参数无效（空指针、非法等级）与尚未初始化不计入丢失。两项各自单调不降，32 位回绕时用无符号差值。

所有公开函数返回 `Service_StatusTypeDef`；`Service_Log_Post()` 的日志等级使用
`Service_Log_LevelTypeDef`，不向调用者泄漏 `Components/log` 的类型。

## 编译期依赖

- `LOG_Process()`、`LOG_Printf()`、`LOG_GetStats()`；
- FreeRTOS queue Interface。

## 运行时请求与事件路径

普通 Task 经 `Service_Log_Post()` 投递，Log task 经 `Service_Log_Consume()` 向下调用日志核心。当前没有硬件 ISR 直接进入本 Module；ISR 如需日志只能先通知普通任务。

## 资源与约束

- 队列深度宏在 `log_service_config.h`，由 `log_service.h` 再导出；其他 Module 不得直接包含 config。
- 所有权路径固定为 `free → producer → ready → Log task → free`；
- `tag` 使用静态存储期字符串（通常是字符串字面量），避免异步投递后调用者栈或临时对象失效；
- 仅普通任务可调用，不支持 ISR；队列满时不等待并返回错误。
- `Service_Log_Init()` 必须早于所有可能投递日志的任务。
- **消息池深度与节拍（DIAG-3）**。静态消息池和两个指针队列深度 56，每块正文 128 B。与 45 块相比，ARM 上多占静态 RAM 11 × 136 = 1,496 B，FreeRTOS 两个指针队列总共多 88 B。Log task 每 5 ms 最多转交一条，核心队列 5 条，满时暂不取。一次 45 行突发加压力钩子 3 行后余 8 块，核算及限制见 [Monitor](../../APP/tasks/monitor/README.md)。USB 不读等情况下累计丢失数见 Health。Debug 构建另有 `FSLOCK`、`CATLOCK`、`UICELL`、`DISPLAY` 汇总。

## 开机早期的丢行（每次开机 `Health` 的 `log_core=5(+5)`）

调度器启动前，日志核心队列深度为 5，满时丢最旧的行并计入 `DroppedCount`。正常开机共 10 行，分别是日志、Platform、RPKC1 包身份、四项必需资源、字体汇总、资源总耗时和资源成功。保留最新 5 行，从 `Loaded id=3` 起可见。v6 将五项 FONT 的长度合到一行，避免多丢四行。可选项失败会额外输出 WARN，早期 WARN 也可能被覆盖，以汇总和 GUI 的选档日志核对。

- **`BOOT: FW` 没丢**（行尾 `hooks=<清单>` 列出编入的测试钩子，格式见 [cmake/README](../../cmake/README.md)；超长时 `hooks=` 另投紧随的一行）：它是调度器启动之后由 Create Task 经 `Service_Log_Post()` 投的，走 45 块的 Service 消息池，不经过核心队列在 Log Task 起来之前的堆积。`HOOK:` 行同理（在后台任务、前台任务或音频读取任务里投）。
- 正常开机首批预期 `log_core=5(+5)`，之后应为 `(+0)`。每次改字号新增一条 GUI 解码日志，首次四档都解码失败时最多五条（各一条和一条回退），不作周期性投递。在上文 34 行突发基础上剩余至少 6 块。

## 命名

公开 Interface 使用 `Service_Log_*`；私有类型、静态对象和局部变量使用 `snake_case`。
