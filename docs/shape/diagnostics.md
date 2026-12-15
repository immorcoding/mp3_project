# Diagnostics

错误解释与日志交付边界；通用错误模型沿用 [Architecture](architecture.md) ARC-9，ISR 边界沿用 ARC-10；调试中的易误判情况见 [错误观察对照](sources/diagnostic-observations.md)。

Next id: DIAG-8

## Pillars

- 一次调用结果不替代持续生命周期。
- 日志入队、被输出接受和主机显示分别判断。
- 诊断保留故障证据，不改变产品执行与缓冲所有权。

## logging

日志的并发接缝与异步缓冲寿命。

### Rules

- **DIAG-1** · settled · 调度器启动后只有 Log Task 消费无锁日志核心；其他普通任务经先初始化的 Service_Log 非阻塞投递，tag 使用静态存储期字符串，文本由消息块复制。_Why:_ 核心不支持并发，队列复制块指针而不延长 tag 生命周期。_Source:_ [ADR-0004](../adr/0004-log-single-consumer-and-output-adapter.md)、[Service Log](../../Service/log/README.md) _Check:_ code-review 规范轴 核对生产者、单消费者和消息所有权。
- **DIAG-2** · settled · 异步输出 Adapter 持有独立持久发送缓冲，提交后直到后端结束读取才复用；核心出队只表示 Adapter 已接受，不表示主机已收到。_Why:_ 出队后的核心槽位可立即复用，USB 仍异步读取提交指针。_Source:_ [USB 日志 Adapter](../../Adapters/stm32_hal/log_usb_cdc/README.md) _Check:_ code-review 规范轴核对异步提交、完成与缓冲复用。
- **DIAG-3** · provisional · ISR 回调不调用 `Service_Log_Post`；每帧路径只投边沿触发、每轮有上限的故障行（如触摸故障：首次失败、恢复、停用，一轮最多 3 行），不记逐帧事件，新增这类行时重算消息池；播放 INFO 只在命令与曲目边界由播放任务记（标签 `PLAYBACK`），文本只含曲库序号、停止原因名与数值字段（时间、字节偏移、耗时），不含文件名；INFO 日志记已发生的结果，不记意图，且在动作成功后记。_Why:_ 日志投递占消息池且不属实时预算，但故障必须留痕（spec #230）；文件名转换属曲名数据路径。_Source:_ [播放任务](../../APP/tasks/playback/README.md)、[#224](https://github.com/immorcoding/mp3_project/issues/224)、[#108](https://github.com/immorcoding/mp3_project/issues/108)、[0.9.0 板级验收](https://github.com/immorcoding/mp3_project/issues/168)
- **DIAG-4** · exploring · 读标签按六类原因计数：无 ID3v2、帧缺失、解码失败、超读取上限、打开失败、读取错误；无 ID3v2 与帧缺失是正常情形，只计数；曲名需求每次读取记一行 INFO（位置、来源与原因名、读取次数、标签读取耗时 µs，打开耗时另记 `open=` µs、与标签读取分开），后四类原因另记一行 WARN；Queue 窗口逐行不记，加载完成时仅在本窗出现 WARN 级原因、单行打开超过 30 ms 或整窗超过 0.5 s（初值，配置常量）时记一行汇总，1 s 保留为单行日志阈值；文本只含播放列表位置与原因名，不含文件名、标题或歌手。_Why:_ 大量无标签曲目不能刷屏，滚动 Queue 不能占满消息池；汇总阈值跟随用户感受到的打开预算（STOR-17）；文件名与标题的转换属曲名数据路径（同 DIAG-3）。_Source:_ [标签诊断与验收](https://github.com/immorcoding/mp3_project/issues/134)、[0.8.0 spec](https://github.com/immorcoding/mp3_project/issues/135)、[0.9.0 板级验收](https://github.com/immorcoding/mp3_project/issues/168)
- **DIAG-5** · exploring · 跳转与开流只在边界上记日志：播放任务在每次真正执行的跳转成功后记一行 `Seek` INFO（PLAYING 在输出重新起播时，PAUSED 在预填完成时；含序号、目标、落点、字节偏移、映射方式与是否钳位、DWT 时延），被忽略的只记 DEBUG，被合并或作废的不记；音频读取任务每次开流与重开流记一行 `Stream` INFO（位置、偏移、打开与 lseek 耗时）；文件定位符核对失败记 `Locator miss` WARN 并累加计数；文本只含序号、数值与原因名，不含文件名。_Why:_ 跳转精度、时延与打开耗时要有固件出口才能板测（WF-12）；连续拖动不能刷屏占满消息池。_Source:_ [0.9.0 板级验收](https://github.com/immorcoding/mp3_project/issues/168)、[0.9.0 spec](https://github.com/immorcoding/mp3_project/issues/172)

### References

- [Service Log](../../Service/log/README.md)：消息池所有权与任务接缝；[Log Component](../../Components/log/README.md)：核心队列；[USB Adapter](../../Adapters/stm32_hal/log_usb_cdc/README.md)：就绪和异步输出。

### Proposed

- 2026-11-16 · provisional · DIAG-3 补一句：新增常开日志行或任务前，按 `MONITOR_TASK_CONCURRENT_MAX + 5 + MONITOR_POOL_OTHER_WORST_LINES + MONITOR_POOL_SPARE_MIN ≤ LOG_SERVICE_QUEUE_LENGTH` 重算消息池（现为 11 + 5 + 18 + 8 = 42 ≤ 45，`monitor_task.c` 的 `_Static_assert` 守住），汇总类日志注明节拍；一轮曲库扫描最多 3 行日志（第一条 WARN、一条 ERROR、`Scan done`），目录打不开一类的 WARN 每轮只记第一条，其余计入 `skipped=`。_Why:_ 池只有 45 块，Log 任务每 5 ms 转交一条；#218 的保守口径最坏同时到达 34 行（池从 30 加到 45），每加一个任务或一种常开日志行就吃掉余量。（queued: 无人值守 drain，#204、#208、#212、#213、#215、#218、#220 inbox 合并；池深 45 是用户 2026-11-06 的决定）

### Signals

- 2026-11-01 · friction · DIAG-4 · 曲名 INFO 的 `us=` 现为标签读取耗时（整行耗时减去 `open=`），窗口汇总行的 `max=`、`us=`、`top=` 仍含打开；汇总行新增 `omax=<本窗最长单次打开>`，其中一个触发条件仍是单行读取（含打开）超过防御阈值（0.10.0 前是 T_data/2，之后是 1 s）。建议 DIAG-4 的文字写明“`us=` 不含打开、`max/us/top` 含打开、新增 `omax=`”。汇总行 12 行窗口、十位数极端取值会超出 Service Log 单条 128 B 并丢尾部计数（现实取值约 120 字符）。
- 2026-11-01 · friction · DIAG-5 · 音频读取任务（原 Storage）的 `Stream` INFO 只在开启成功后记（`off=` 为请求的 `AudioOffset`，未钳位；`lseek=` 是最后一次定位到区间起点加偏移的耗时）；开启失败不记，失败时只有停止原因可查。需要失败也留痕时另开票（#179）。
- 2026-12-14 · cite · DIAG-1 · #224：Platform 不能依赖 Service_Log，调度器启动后的触摸故障改为 Platform 累积故障报告（`Platform_Touch_TakeFaultReport()`），GUI Service 在 `Service_GUI_Process()` 里 `lv_timer_handler()` 之后取走并投递，原读点路径的 `LOG_Printf()` 删除；与 `Platform_Flash_GetVolumeDiagnostics()` 同一“查询/取走报告”模式，可考虑写进 DIAG-1 或 ARC。
- 2026-12-14 · friction · DIAG-3 · #225 扫描放弃诊断并入原有 `Scan done res=aborted` 行（行尾 `at=… status=… sd=… dev=… port=…`），第一次静默重试另记 INFO `Scan retry …`，与节流 WARN 共用“结束前第一行”的名额，所以“一轮扫描最多 3 行”的上界与消息池核算不变；代价是名额被重试行占用后，同一轮的 WARN 改计入 `skipped=`。要两者各占一行，上界改 4 行并重算 `MONITOR_POOL_OTHER_WORST_LINES`（18 → 19，43 ≤ 45）。

## evidence

板测证据的总原则：时延怎么算、哪些常开、测试钩子。

### Rules

- **DIAG-6** · exploring · 板测用的时延一律在固件里算好再输出，日志时间戳是输出时刻，不能相减；边界上的结果常开（切歌到出声、扫描结束、卷路径、Abort 结果、写 `CARD_REMOVED` 的时延）；周期汇总进 Monitor 5 s 一批（欠载、CPU 占比、日志丢失数）；持锁统计（每把锁的最长持有、最长等待和对应操作，含 `ui_cell` 和曲库短锁）和显示延迟汇总走同一个编译开关，Debug 开、Release 关，只出汇总。_Why:_ 验收项要有固件出口（WF-12）；消息池只有 45 块（原 30 块，用户 2026-11-06 在 #218 决定加深），逐次打点会挤掉别的日志。_Source:_ [0.10.0 板级验收](https://github.com/immorcoding/mp3_project/issues/198)、[迁移切片与分支顺序](https://github.com/immorcoding/mp3_project/issues/201)、[0.10.0 spec](https://github.com/immorcoding/mp3_project/issues/202)
- **DIAG-7** · exploring · 产品固件走不到的验收场景用测试钩子：合入主线，每个场景一个默认关闭的编译开关，写成 `if (开关)` 让默认构建也编译，发布构建不开；启动日志打印开了哪些钩子。_Why:_ 证据要留在最终提交上，不靠丢弃分支；默认也编译，钩子才不会烂掉，FULL 也不用多编一版。_Source:_ [0.10.0 板级验收](https://github.com/immorcoding/mp3_project/issues/198)、[迁移切片与分支顺序](https://github.com/immorcoding/mp3_project/issues/201)

### Proposed

- 2026-11-16 · exploring · DIAG-7 补两句落地约定：① 每个钩子在所属模块首次初始化时投一行 WARN（标签 `HOOK`，串口里是 `HOOK: <名字> ON <参数>`，没有就是没开），结果行用各自的标签；② 开关是模块配置头里的宏（默认 `0U`，写成 `if (宏 != 0U)`），根 `CMakeLists.txt` 提供同名缓存变量 `MP3_HOOK_<场景>`，Debug 以外的构建类型打开直接报错；作业表里的注册项写成 `(开关 != 0U) ? step : NULL`，让默认构建既编译钩子源文件、又因符号不被引用而被 `--gc-sections` 丢掉；钩子构建会改变被测路径的时序，对应的时序行必须在钩子关闭的构建上量。_Why:_ 已有迟到 DMA、假抖动、Flash 压力、定位符失效、翻页注入五个钩子照此落地，每个钩子都要同样三样东西。（queued: 无人值守 drain，#209、#211、#213、#215、#218 inbox 合并）

### Signals

- 2026-12-14 · cite · DIAG-7 · 新增 Debug 专用钩子 `MP3_HOOK_TOUCH_FAULT`（0 关、1 约 6 s 一次单次读失败、2 读点约 10 s 后连续失败；发布构建 configure 报错），宏 `PLATFORM_TOUCH_HOOK_FAULT` 在 `platform_touch_config.h`（#224）。
- 2026-12-14 · friction · DIAG-7 · 触摸故障钩子没有 `HOOK: … ON` 启动行：触摸初始化早于调度器，那时投的行会被开机早期核心队列挤掉，Platform 又不能调 Service_Log；改由故障行里的 `bus=INJECTED` 自证（看到就是开着，整段板测没有就是没开）。2026-12-15 板测照此判定无误。建议 DIAG-7 写明：初始化早于调度器的模块，用首条结果行里的注入标记代替启动行。
- 2026-12-15 · cite · DIAG-7 · 启动行改为 `BOOT: FW <版本> <构建类型> hooks=<清单>`，列出编入的全部 `MP3_HOOK_*` 钩子及其值（全关与发布构建为 `hooks=none`），清单在 configure 时由缓存变量生成、与版本串同一生成头（`FW_HOOKS_STRING`），超 127 字符时 `hooks=…` 拆成第二行。同提交不同钩子的固件（如 `TOUCH_FAULT=1`/`=2`）由此可分，上一条 friction 的“无启动行”有了统一出口。起因：0.10.1 板测两版启动日志相同，误留错固件 10 次复位。
