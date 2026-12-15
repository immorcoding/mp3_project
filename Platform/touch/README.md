# Platform Touch

本 Module 装配当前 PCB 唯一的 FT6X36 系列触摸控制器、CubeMX I2C2、`TP_RST` GPIO 和本板 7-bit I2C 地址。它对上隐藏 HAL Handle、复位电平和地址表示，提供初始化、Chip ID 与第一触点原始坐标读取能力。

## 公开 Interface

- `Platform_Touch_Init()`：绑定当前板的 I2C2/TP_RST Context，执行一次启动初始化并确认 I2C 可访问；
- `Platform_Touch_IsAvailable()`：查询触摸是否仍可读取；该查询不会访问 I2C；
- `Platform_Touch_ReadID()`：读取当前控制器的原始 Chip ID。
- `Platform_Touch_ReadRawPoint()`：读取第一触点的按下状态和原始 X/Y；无触摸时返回 `PLATFORM_OK` 且 `IsPressed` 为 false。本帧读失败返回 `PLATFORM_TOUCH_ERROR`、`IsPressed` 为 false，并已重置 I2C2 供下一帧重试；初始化失败或连续失败已满约 1 s（停用）时立即返回 `PLATFORM_TOUCH_ERROR`，不再访问 I2C（HWD-7）。
- `Platform_Touch_TakeFaultReport()`：取走自上次取走以来的读点故障报告（`Platform_Touch_FaultReportTypeDef`）：事件位 `FAILED`（一轮故障的首次失败，带总线错误种类 `BERR`/`ARLO`/`NACK`/`TIMEOUT`/`OTHER`，注入的失败为 `INJECTED`）、`RECOVERED`（带恢复前的连续失败次数）、`DISABLED`（带停用前的连续失败次数与从第一次失败到停用的毫秒数）。有事件返回 true；不访问 I2C。

## 编译期依赖与装配

- `Components/ft6x36` 的 Device Interface；
- `Adapters/stm32_hal/ft6x36_i2c` 的 Bind Interface 与 Context；
- CubeMX 的 `hi2c2`、`TP_RST` GPIO 定义和 HAL 类型。

## 运行时请求与事件路径

`Platform_Init()` 在 LCD 初始化完成后、FreeRTOS 调度器启动前调用 `Platform_Touch_Init()`；Platform 向下调用 FT6X36 Device，Device 经已绑定 STM32 HAL Adapter 完成 TP_RST 时序和 I2C2 地址探测。运行阶段，GUI Service 的 LVGL 输入回调先检查 `Platform_Touch_IsAvailable()`，仅在可用时才调用 `Platform_Touch_ReadRawPoint()`。`TP_IRQ` 只保留 CubeMX EXTI 配置，当前不注册回调。

### 读点失败恢复（HWD-7、#224）

```text
Platform_Touch_ReadRawPoint()
  -> FT6X36_ReadRawPoint() 失败
  -> 立即读 HAL I2C 错误码（Adapter GetBusError，重置会清零它）并归为 BERR/ARLO/NACK/TIMEOUT/OTHER
  -> platform_touch_fault_on_failure(…, HAL_GetTick())：连续失败计数 +1，本轮第一次失败时开始计时
       未满 1 s：Adapter ResetBus()（HAL_I2C_DeInit + HAL_I2C_Init，写回原滤波配置）
                 -> FT6X36_ClearReadError()（Device 从 ERROR 回到 READY，不复位芯片）
                 -> 本帧报告释放，下一帧照常读
       满 1 s：  能力切为不可用，之后只报告释放、不再访问 I2C（与原降级一致）
  任何一次读成功：platform_touch_fault_on_success() 清零计数并结束本轮计时
```

- 不在运行期调用 `FT6X36_Init()`（TP_RST 时序阻塞约 0.2 s），也不做 I2C 总线清除（SCL 脉冲）。I2C2 只有触摸在用，重置只在 GUI Task 中发生。
- 重置或清除本身失败不单独处理：下一帧读取会再失败并计数，最终按上限停用。
- 计数与判定在 `platform_touch_fault.c`（不依赖 HAL，主机测试 [`Tests/touch`](../../Tests/touch/README.md)）；I2C 重置与 HAL 交互只有板测覆盖。
- 停用时长 `PLATFORM_TOUCH_FAULT_DISABLE_MS` = 1000 ms，按时间算、不按次数折算（用户 2026-12-14 决定）：从本轮连续失败的第一次起，用 HAL 毫秒时基计时，某次失败时已满 1000 ms 即停用。快速失败（NACK、BERR、ARLO，微秒级）每 16 ms 一次，约第 64 次、1008 ms 停用；超时类失败每次另阻塞至多 `PLATFORM_TOUCH_I2C_TIMEOUT_MS`（100 ms），约 116 ms 一次，约第 10 次、1044 ms 停用。所以停用不会因失败变慢而推迟到数秒之后。判定只在失败时做，读成功即结束本轮。

### 日志出口（DIAG-1、DIAG-3）

调度器启动后本 Module 不写日志：`LOG_Printf()` 直接进日志核心，只允许启动阶段或 Log Task 调用（DIAG-1），而 Platform 不能依赖 Service_Log。故障事件累积在报告里，由 GUI Service 在 `Service_GUI_Process()` 中、LVGL 读点回调之外取走，经 `Service_Log_Post()` 记 `TOUCH` 标签：

- WARN `Read failed: bus=<种类>, frame dropped, I2C reset.`：一轮故障的首次失败；
- INFO `Recovered after <n> failed reads.`：恢复；
- ERROR `Disabled after <n> consecutive failed reads in <ms> ms; touch stays released.`：停用。

正常读点没有报告、不投递；每轮故障最多这三行，同一轮的后续失败不再记。消息池核算：触摸故障行只在故障时出现，不是常开行；插卡干扰（板测 T3）时与插卡 8 行同时到达的是首次失败与恢复 2 行，最坏同时到达 34 + 2 = 36 行，池 45 块仍留 9 块，不低于 `MONITOR_POOL_SPARE_MIN`（8），所以不改 `MONITOR_POOL_OTHER_WORST_LINES`。`Platform_Touch_Init()`、`Platform_Touch_ReadID()` 的 `LOG_Printf()` 只在调度器启动前的 `Platform_Init()` 中执行，符合 DIAG-1。

### 故障注入钩子（板测 T1/T2）

Debug 构建专用，默认关闭；configure 时 `cmake --preset firmware-debug -DMP3_HOOK_TOUCH_FAULT=<模式>` 打开，关掉要显式 `-DMP3_HOOK_TOUCH_FAULT=0`，发布构建打开会在 configure 时报错。注入的失败不访问 I2C，按总线错误 `INJECTED`（日志 `bus=INJECTED`；开机就能认出：启动行 `BOOT: FW … hooks=touch_fault:<模式>` 列出编入的钩子，触摸初始化早于调度器所以没有自己的 `HOOK: … ON` 行）走真实的丢帧、重置 I2C、计数与日志路径。开关写成 `if (宏 == 模式)`，默认构建也编译（DIAG-7）。DIAG-7 要求的启动行 `HOOK: … ON` 没有做：`Platform_Touch_Init()` 在调度器启动前，那时的 `LOG_Printf()` 行会被开机早期的 5 条核心队列挤掉（见 [Service Log](../../Service/log/README.md)“开机早期的丢行”），Platform 又不能调 `Service_Log`；改以 `bus=INJECTED` 自证。

| 模式 | 行为 | 用于 |
|---|---|---|
| `1` | 每 `PLATFORM_TOUCH_HOOK_FAULT_SINGLE_EVERY`（375）次读点注入一次失败，约 6 s 一次，1 min 约 10 次 | T1：每次一行 WARN 加一行 `Recovered after 1 failed reads.`，无停用 |
| `2` | GUI 开始读点后第 `PLATFORM_TOUCH_HOOK_FAULT_CONTINUOUS_AFTER`（625）次起每次失败，约 10 s 后开始，满 1 s 停用 | T2：一行 `Read failed: bus=INJECTED, …` WARN，约 1 s 后一行 ERROR `Disabled after <n> consecutive failed reads in <ms> ms; touch stays released.`，`<ms>` 为 1000 至约 1020，`<n>` 约 63–64（随读点周期抖动） |

## 禁止依赖与约束

- 不创建 FreeRTOS Task、不调用 LVGL、不转换屏幕坐标或解释手势；
- 不设置 LCD 电源轨；`Platform_Init()` 必须先完成 LCD 初始化以开启并稳定 ALDO2，再调用初始化；
- 不直接向 APP 泄漏 `hi2c2`、GPIO、Adapter Context 或 HAL 状态。

## 私有配置

`platform_touch_config.h` 保存本板触摸地址、I2C 探测次数和同步超时、连续读失败上限与故障注入钩子；复位时序属于 STM32 HAL FT6X36 I2C Adapter 私有配置，芯片寄存器属于 FT6X36 Device 私有配置。

## 命名

跨层公开 Interface 使用 `Platform_Touch_*`；文件内私有实例使用 `hplatform_touch*`；Module 内的失败计数块使用 `platform_touch_fault_*`。
